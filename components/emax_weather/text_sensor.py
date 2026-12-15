import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_EMAX_WEATHER_ID, EmaxWeather

DEPENDENCIES = ["emax_weather"]

CONF_LAST_FRAME = "last_frame"
CONF_STATION = "station"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EMAX_WEATHER_ID): cv.use_id(EmaxWeather),
        # Hex of the last accepted frame, for comparison with rtl_433.
        cv.Optional(CONF_LAST_FRAME): text_sensor.text_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        # "<model> id <id> ch <channel>" of the last accepted frame.
        cv.Optional(CONF_STATION): text_sensor.text_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_EMAX_WEATHER_ID])
    if CONF_LAST_FRAME in config:
        sens = await text_sensor.new_text_sensor(config[CONF_LAST_FRAME])
        cg.add(hub.set_last_frame_text_sensor(sens))
    if CONF_STATION in config:
        sens = await text_sensor.new_text_sensor(config[CONF_STATION])
        cg.add(hub.set_station_text_sensor(sens))
