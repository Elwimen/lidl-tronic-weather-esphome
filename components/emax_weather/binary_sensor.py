import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_BATTERY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_EMAX_WEATHER_ID, EmaxWeather

DEPENDENCIES = ["emax_weather"]

CONF_BATTERY_LOW = "battery_low"
CONF_PAIRING = "pairing"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_EMAX_WEATHER_ID): cv.use_id(EmaxWeather),
        cv.Optional(CONF_BATTERY_LOW): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_BATTERY,
        ),
        # Set while the sensor's pairing button is pressed (rtl_433 "pairing").
        cv.Optional(CONF_PAIRING): binary_sensor.binary_sensor_schema(
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_EMAX_WEATHER_ID])
    if CONF_BATTERY_LOW in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_BATTERY_LOW])
        cg.add(hub.set_battery_low_binary_sensor(sens))
    if CONF_PAIRING in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_PAIRING])
        cg.add(hub.set_pairing_binary_sensor(sens))
