"""Emax / Lidl TRONIC / Auriol HG11911 weather-station receiver for ESPHome.

Listens to an ``sx126x`` (SX1261/62/68, LLCC68) or ``sx127x`` (SX1276/77/78/79,
RFM95/96) radio configured for the Emax FSK frame and decodes it the same way
as rtl_433's emax.c (decoder 215). Receive only.
"""

import zlib

import esphome.codegen as cg
from esphome.components import sx126x, sx127x
import esphome.config_validation as cv
from esphome.const import CONF_ID
from esphome.core import CORE
import esphome.final_validate as fv

CODEOWNERS = []
MULTI_CONF = True

CONF_EMAX_WEATHER_ID = "emax_weather_id"
CONF_STATION_ID = "station_id"
CONF_REPEAT_WINDOW = "repeat_window"
CONF_AUTO_ASSIGN = "auto_assign"

emax_weather_ns = cg.esphome_ns.namespace("emax_weather")
EmaxWeather = emax_weather_ns.class_("EmaxWeather", cg.Component)

CONF_SX126X_ID = "sx126x_id"
CONF_SX127X_ID = "sx127x_id"

def _validate(config):
    if CONF_SX126X_ID in config and CONF_SX127X_ID in config:
        raise cv.Invalid("Give only one of sx126x_id or sx127x_id")
    if CONF_STATION_ID in config and config[CONF_AUTO_ASSIGN]:
        raise cv.Invalid("Use either station_id or auto_assign, not both")
    return config


CONFIG_SCHEMA = cv.All(cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(EmaxWeather),
        # The radio: at most one of these two (the id of its sx126x: or
        # sx127x: block). Leave both out when the config has only one radio.
        cv.Optional(CONF_SX126X_ID): cv.use_id(sx126x.SX126x),
        cv.Optional(CONF_SX127X_ID): cv.use_id(sx127x.SX127x),
        # The "id" rtl_433 prints for the outdoor unit (decimal or 0x hex).
        # Omit it only for discovery: then every Emax weather station in
        # range is published, neighbours included.
        cv.Optional(CONF_STATION_ID): cv.int_range(min=0, max=0xFFF),
        # Neighbour slot: take the first station that no other emax_weather
        # block takes (heard in two bursts), remember it in flash.
        cv.Optional(CONF_AUTO_ASSIGN, default=False): cv.boolean,
        # The sensor sends each frame several times in one burst.
        cv.Optional(
            CONF_REPEAT_WINDOW, default="5s"
        ): cv.positive_time_period_milliseconds,
    }
).extend(cv.COMPONENT_SCHEMA), _validate)


def _radios(full_config):
    return [(dom, c[CONF_ID]) for dom in ("sx126x", "sx127x") for c in full_config.get(dom, [])]


def _final_validate(config):
    if CONF_SX126X_ID not in config and CONF_SX127X_ID not in config:
        n = len(_radios(fv.full_config.get()))
        if n != 1:
            raise cv.Invalid(
                f"Found {n} sx126x/sx127x radios: set sx126x_id or sx127x_id"
            )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    if CONF_SX126X_ID in config:
        dom, radio_id = "sx126x", config[CONF_SX126X_ID]
    elif CONF_SX127X_ID in config:
        dom, radio_id = "sx127x", config[CONF_SX127X_ID]
    else:
        dom, radio_id = _radios(CORE.config)[0]
    cg.add_define(f"EMAX_WEATHER_{dom.upper()}")
    radio = await cg.get_variable(radio_id)
    cg.add(radio.register_listener(var))
    if CONF_STATION_ID in config:
        cg.add(var.set_station_id(config[CONF_STATION_ID]))
    if config[CONF_AUTO_ASSIGN]:
        # Flash key for the claimed station, stable while the id is unchanged.
        pref_hash = zlib.crc32(f"emax_weather:{config[CONF_ID].id}".encode())
        cg.add(var.set_auto_assign(pref_hash))
    cg.add(var.set_repeat_window(config[CONF_REPEAT_WINDOW]))
