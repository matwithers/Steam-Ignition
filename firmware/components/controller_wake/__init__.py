# SPDX-License-Identifier: GPL-3.0-or-later
"""controller_wake: wake the PC when a paired game controller is switched on.

While active, the ESP32 takes on the PC's Bluetooth address and listens with the raw
Bluetooth controller (no host stack, so it is light on RAM):

* Classic (BR/EDR): page scan on. A controller that pages the PC's address (DualSense,
  DualShock 4, Switch Pro, 8BitDo...) is seen as an incoming connection request, which is
  rejected straight away so the controller keeps trying and connects to the PC once it is up.
* BLE: passive scan. Adverts from an allowed controller address (Xbox Series...) and
  directed adverts addressed to the PC's address are reported.
"""

from esphome import automation
import esphome.codegen as cg
from esphome.components import esp32
from esphome.components.esp32.const import VARIANT_ESP32
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TRIGGER_ID

CODEOWNERS = ["@matwithers"]
DEPENDENCIES = ["esp32"]
CONFLICTS_WITH = ["esp32_ble", "esp32_ble_tracker", "esp32_ble_server", "esp32_improv"]

CONF_CLASSIC = "classic"
CONF_BLE = "ble"
CONF_HOST_ADDRESS = "host_address"
CONF_CONTROLLERS = "controllers"
CONF_COOLDOWN = "cooldown"
CONF_MIN_RSSI = "min_rssi"
CONF_ON_CONTROLLER_DETECTED = "on_controller_detected"
CONF_ON_DEVICE_SEEN = "on_device_seen"
CONF_ON_CONTROLLER_REFUSED = "on_controller_refused"

controller_wake_ns = cg.esphome_ns.namespace("controller_wake")
ControllerWake = controller_wake_ns.class_("ControllerWake", cg.Component)
DetectedTrigger = controller_wake_ns.class_(
    "DetectedTrigger", automation.Trigger.template(cg.std_string, cg.std_string)
)
SeenTrigger = controller_wake_ns.class_(
    "SeenTrigger", automation.Trigger.template(cg.std_string, cg.std_string)
)
RefusedTrigger = controller_wake_ns.class_(
    "RefusedTrigger", automation.Trigger.template(cg.std_string, cg.std_string)
)

StartAction = controller_wake_ns.class_("StartAction", automation.Action)
StopAction = controller_wake_ns.class_("StopAction", automation.Action)


def _validate_variant(config):
    variant = esp32.get_esp32_variant()
    if config[CONF_CLASSIC] and variant != VARIANT_ESP32:
        raise cv.Invalid(
            f"Classic Bluetooth needs the original ESP32, not {variant}. Set classic: false."
        )
    if not config[CONF_CLASSIC] and not config[CONF_BLE]:
        raise cv.Invalid("Enable at least one of classic or ble")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ControllerWake),
            cv.Optional(CONF_CLASSIC, default=True): cv.boolean,
            cv.Optional(CONF_BLE, default=True): cv.boolean,
            cv.Optional(CONF_HOST_ADDRESS, default=""): cv.string,
            cv.Optional(CONF_CONTROLLERS, default=""): cv.string,
            cv.Optional(
                CONF_COOLDOWN, default="20s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_MIN_RSSI, default=-100): cv.int_range(min=-127, max=0),
            cv.Optional(CONF_ON_CONTROLLER_DETECTED): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(DetectedTrigger)}
            ),
            cv.Optional(CONF_ON_DEVICE_SEEN): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(SeenTrigger)}
            ),
            # A game controller that is not on the allowed list tried to wake the PC.
            cv.Optional(CONF_ON_CONTROLLER_REFUSED): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(RefusedTrigger)}
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
    _validate_variant,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_classic_enabled(config[CONF_CLASSIC]))
    cg.add(var.set_ble_enabled(config[CONF_BLE]))
    cg.add(var.set_cooldown(config[CONF_COOLDOWN]))
    cg.add(var.set_min_rssi(config[CONF_MIN_RSSI]))
    if config[CONF_HOST_ADDRESS]:
        cg.add(var.set_host_address(config[CONF_HOST_ADDRESS]))
    if config[CONF_CONTROLLERS]:
        cg.add(var.set_controllers(config[CONF_CONTROLLERS]))

    for conf in config.get(CONF_ON_CONTROLLER_DETECTED, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(
            trigger, [(cg.std_string, "address"), (cg.std_string, "kind")], conf
        )
    for conf in config.get(CONF_ON_DEVICE_SEEN, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(
            trigger, [(cg.std_string, "address"), (cg.std_string, "kind")], conf
        )
    for conf in config.get(CONF_ON_CONTROLLER_REFUSED, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(
            trigger, [(cg.std_string, "address"), (cg.std_string, "kind")], conf
        )

    # Bluetooth controller only, reached through VHCI. No Bluedroid or NimBLE host stack.
    esp32.include_builtin_idf_component("bt")
    esp32.add_idf_sdkconfig_option("CONFIG_BT_ENABLED", True)
    esp32.add_idf_sdkconfig_option("CONFIG_BT_CONTROLLER_ENABLED", True)
    esp32.add_idf_sdkconfig_option("CONFIG_BT_CONTROLLER_ONLY", True)
    esp32.add_idf_sdkconfig_option("CONFIG_BT_BLUEDROID_ENABLED", False)
    esp32.add_idf_sdkconfig_option("CONFIG_BT_NIMBLE_ENABLED", False)
    if esp32.get_esp32_variant() == VARIANT_ESP32:
        classic, ble = config[CONF_CLASSIC], config[CONF_BLE]
        esp32.add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_MODE_BTDM", classic and ble)
        esp32.add_idf_sdkconfig_option(
            "CONFIG_BTDM_CTRL_MODE_BR_EDR_ONLY", classic and not ble
        )
        esp32.add_idf_sdkconfig_option(
            "CONFIG_BTDM_CTRL_MODE_BLE_ONLY", ble and not classic
        )
        esp32.add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_HCI_MODE_VHCI", True)
        # Classic page scan needs at least one ACL link slot in the controller.
        if classic:
            esp32.add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_BR_EDR_MAX_ACL_CONN", 1)
            esp32.add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_BR_EDR_MAX_SYNC_CONN", 0)
        if ble:
            esp32.add_idf_sdkconfig_option("CONFIG_BTDM_CTRL_BLE_MAX_CONN", 1)


CONTROLLER_WAKE_ACTION_SCHEMA = automation.maybe_simple_id(
    {cv.GenerateID(): cv.use_id(ControllerWake)}
)


@automation.register_action(
    "controller_wake.start", StartAction, CONTROLLER_WAKE_ACTION_SCHEMA, synchronous=True
)
@automation.register_action(
    "controller_wake.stop", StopAction, CONTROLLER_WAKE_ACTION_SCHEMA, synchronous=True
)
async def controller_wake_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var
