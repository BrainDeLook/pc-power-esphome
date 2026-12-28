import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor, switch, update

DEPENDENCIES = ["wifi", "esp8266", "api", "ota"]
Release = cg.esphome_ns.namespace("pc_release").class_("Release", update.UpdateEntity, cg.Component)
CONFIG_SCHEMA = update.update_schema(Release, device_class="firmware").extend({
    cv.Required("sequence"): cv.positive_int,
    cv.Required("power"): cv.use_id(switch.Switch),
    cv.Required("ready"): cv.use_id(binary_sensor.BinarySensor),
}).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = await update.new_update(config)
    cg.add(var.configure(config["sequence"], await cg.get_variable(config["power"]), await cg.get_variable(config["ready"])))
    cg.add_define("USE_OTA_ENCRYPTION_REQUIRED")
    cg.add_library("ESP8266HTTPClient", None)
    await cg.register_component(var, config)
