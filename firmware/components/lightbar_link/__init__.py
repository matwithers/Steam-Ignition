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

The bridge adds "v=<n>" (its BRIDGE_VERSION) to each line, and the board's hello adds
"bridge=<n>", the version this firmware was built with. That number is read from
linux/c0m4t-lightbar.py at build time, so the two can't drift apart; bridge_status() turns the
comparison into text for Home Assistant.

The bridge also says "SLEEP" just before the PC sleeps and "BYE off", "BYE reboot" or "BYE stop"
when it is stopped, so dark_means_asleep() can tell sleep from off once the power LED is dark. The
hello's "hold=<ms>" is how long the PC should wait before it sleeps, for the bar's sleep look.

Use it from an addressable_lambda light effect:  id(steamos_bar).render(it);
"""

from pathlib import Path
import re

from esphome import automation
import esphome.codegen as cg
from esphome.components import uart
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NUM_LEDS, CONF_TRIGGER_ID

CODEOWNERS = ["@matwithers"]
DEPENDENCIES = ["uart"]

CONF_SAVE_DELAY = "save_delay"
CONF_ON_STEAM_CHANGE = "on_steam_change"
CONF_BRIDGE_VERSION = "bridge_version"

# The bridge lives in the same repository (also when this component is fetched from GitHub,
# which clones the whole repository).
BRIDGE_SCRIPT = Path(__file__).resolve().parents[3] / "linux" / "c0m4t-lightbar.py"


def _bridge_version_from_script():
    try:
        text = BRIDGE_SCRIPT.read_text(encoding="utf-8")
    except OSError:
        return None
    m = re.search(r"^BRIDGE_VERSION\s*=\s*(\d+)", text, re.MULTILINE)
    return int(m.group(1)) if m else None


def _default_bridge_version(config):
    if CONF_BRIDGE_VERSION not in config:
        version = _bridge_version_from_script()
        if version is None:
            raise cv.Invalid(
                f"Couldn't read BRIDGE_VERSION from {BRIDGE_SCRIPT}; set bridge_version"
            )
        config[CONF_BRIDGE_VERSION] = version
    return config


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
            # The light bar bridge version this firmware goes with. Normally left out: it is
            # read from linux/c0m4t-lightbar.py.
            cv.Optional(CONF_BRIDGE_VERSION): cv.int_range(min=1, max=65535),
            # Runs when SteamOS sends settings that differ from the current ones.
            cv.Optional(CONF_ON_STEAM_CHANGE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(SteamChangeTrigger)}
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(uart.UART_DEVICE_SCHEMA)
    .add_extra(_default_bridge_version)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_num_leds(config[CONF_NUM_LEDS]))
    cg.add(var.set_save_delay(config[CONF_SAVE_DELAY]))
    cg.add(var.set_bridge_version(config[CONF_BRIDGE_VERSION]))
    for conf in config.get(CONF_ON_STEAM_CHANGE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)
