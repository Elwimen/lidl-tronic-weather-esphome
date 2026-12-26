import zlib

import esphome.codegen as cg
from esphome.components import sensor, time as time_
import esphome.config_validation as cv
from esphome.const import (
    CONF_TIME_ID,
    DEVICE_CLASS_HUMIDITY,
    DEVICE_CLASS_ILLUMINANCE,
    DEVICE_CLASS_PRECIPITATION,
    DEVICE_CLASS_SIGNAL_STRENGTH,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_WIND_DIRECTION,
    DEVICE_CLASS_WIND_SPEED,
    ENTITY_CATEGORY_DIAGNOSTIC,
    ICON_COUNTER,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_MEASUREMENT_ANGLE,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_CELSIUS,
    UNIT_DECIBEL_MILLIWATT,
    UNIT_DEGREES,
    UNIT_KILOMETER_PER_HOUR,
    UNIT_LUX,
    UNIT_MILLIMETER,
    UNIT_PERCENT,
)

from . import CONF_EMAX_WEATHER_ID, EmaxWeather

DEPENDENCIES = ["emax_weather"]

CONF_TEMPERATURE = "temperature"
CONF_HUMIDITY = "humidity"
CONF_WIND_SPEED = "wind_speed"
CONF_WIND_GUST = "wind_gust"
CONF_WIND_DIRECTION = "wind_direction"
CONF_RAIN = "rain"
CONF_RAIN_HOUR = "rain_hour"
CONF_RAIN_MONTH = "rain_month"
CONF_UV_INDEX = "uv_index"
CONF_ILLUMINANCE = "illuminance"
CONF_RSSI = "rssi"
CONF_FRAMES_RECEIVED = "frames_received"
CONF_CHECKSUM_ERRORS = "checksum_errors"

SENSORS = {
    CONF_TEMPERATURE: sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_HUMIDITY: sensor.sensor_schema(
        unit_of_measurement=UNIT_PERCENT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_HUMIDITY,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_WIND_SPEED: sensor.sensor_schema(
        unit_of_measurement=UNIT_KILOMETER_PER_HOUR,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_WIND_SPEED,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_WIND_GUST: sensor.sensor_schema(
        unit_of_measurement=UNIT_KILOMETER_PER_HOUR,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_WIND_SPEED,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_WIND_DIRECTION: sensor.sensor_schema(
        unit_of_measurement=UNIT_DEGREES,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_WIND_DIRECTION,
        state_class=STATE_CLASS_MEASUREMENT_ANGLE,
    ),
    # Running counter kept by the sensor; resets when its batteries change.
    CONF_RAIN: sensor.sensor_schema(
        unit_of_measurement=UNIT_MILLIMETER,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_PRECIPITATION,
        state_class=STATE_CLASS_TOTAL_INCREASING,
    ),
    # Rain in the last 60 minutes (rolling).
    CONF_RAIN_HOUR: sensor.sensor_schema(
        unit_of_measurement=UNIT_MILLIMETER,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_PRECIPITATION,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    # Rain in the current calendar month; needs time_id.
    CONF_RAIN_MONTH: sensor.sensor_schema(
        unit_of_measurement=UNIT_MILLIMETER,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_PRECIPITATION,
        state_class=STATE_CLASS_TOTAL_INCREASING,
    ),
    # Only Emax-W6 type stations (frame byte 29 == 0x17) send these two.
    CONF_UV_INDEX: sensor.sensor_schema(
        icon="mdi:weather-sunny-alert",
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_ILLUMINANCE: sensor.sensor_schema(
        unit_of_measurement=UNIT_LUX,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_ILLUMINANCE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_RSSI: sensor.sensor_schema(
        unit_of_measurement=UNIT_DECIBEL_MILLIWATT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_SIGNAL_STRENGTH,
        state_class=STATE_CLASS_MEASUREMENT,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    CONF_FRAMES_RECEIVED: sensor.sensor_schema(
        icon=ICON_COUNTER,
        accuracy_decimals=0,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    CONF_CHECKSUM_ERRORS: sensor.sensor_schema(
        icon=ICON_COUNTER,
        accuracy_decimals=0,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
}

# Part of the flash key: raise it when RainStats::State (rain_stats.h) changes.
RAIN_STATE_VERSION = 1


def _validate(config):
    if CONF_RAIN_MONTH in config and CONF_TIME_ID not in config:
        raise cv.Invalid(f"{CONF_RAIN_MONTH} needs {CONF_TIME_ID}")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_EMAX_WEATHER_ID): cv.use_id(EmaxWeather),
            cv.Optional(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
        }
    ).extend({cv.Optional(key): schema for key, schema in SENSORS.items()}),
    _validate,
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_EMAX_WEATHER_ID])
    for key in SENSORS:
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_sensor")(sens))
    if CONF_RAIN_HOUR in config or CONF_RAIN_MONTH in config:
        key = f"emax_weather:rain{RAIN_STATE_VERSION}:{config[CONF_EMAX_WEATHER_ID].id}"
        cg.add(hub.set_rain_stats(zlib.crc32(key.encode())))
    if CONF_TIME_ID in config:
        cg.add(hub.set_time(await cg.get_variable(config[CONF_TIME_ID])))
