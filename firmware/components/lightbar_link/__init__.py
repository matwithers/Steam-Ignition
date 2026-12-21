# SPDX-License-Identifier: GPL-3.0-or-later
"""lightbar_link: the SteamOS light bar, received over USB serial and drawn by the board.

The PC daemon (linux/c0m4t-lightbar.py) sends Steam's light bar settings as one text line
whenever they change:

    LB <enabled 0|1> <effect> <delay 0-20> <brightness_scale 0-255> <17 colours as RRGGBB>

The board draws the effect itself (rainbow, breath, patrol, ...), so it keeps going while
the PC is booting, and it remembers the last settings in flash (saved after they have been
unchanged for a while, so flash is not worn out). Every two seconds the board also sends
"C0M4T Ignition leds=<n>" so the daemon can find it among other USB-serial devices.
num_leds is the starting count; set_num_leds() changes it at run time (the firmware calls it
from the "Light Bar LEDs" number in Home Assistant).

Use it from an addressable_lambda light effect:  id(steamos_bar).render(it);
"""

from esphome import automation
import esphome.codegen as cg
from esphome.components import uart
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NUM_LEDS, CONF_TRIGGER_ID

CODEOWNERS = ["@matwithers"]
DEPENDENCIES = ["uart"]

CONF_SAVE_DELAY = "save_delay"
CONF_ON_STEAM_CHANGE = "on_steam_change"

lightbar_link_ns = cg.esphome_ns.namespace("lightbar_link")
LightbarLink = lightbar_link_ns.class_("LightbarLink", cg.Component, uart.UARTDevice)
SteamChangeTrigger = lightbar_link_ns.class_(
    "SteamChangeTrigger", automation.Trigger.template()
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(LightbarLink),
            cv.Required(CONF_NUM_LEDS): cv.int_range(min=1, max=256),
            cv.Optional(
                CONF_SAVE_DELAY, default="30s"
            ): cv.positive_time_period_milliseconds,
            # Runs when SteamOS sends settings that differ from the current ones.
            cv.Optional(CONF_ON_STEAM_CHANGE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(SteamChangeTrigger)}
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_num_leds(config[CONF_NUM_LEDS]))
    cg.add(var.set_save_delay(config[CONF_SAVE_DELAY]))
    for conf in config.get(CONF_ON_STEAM_CHANGE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)
