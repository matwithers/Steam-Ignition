# SPDX-License-Identifier: GPL-3.0-or-later
"""bar_status: short light bar animations that say what the PC and the board are doing.

* Waking: a blue pulse from a controller wake until the PC's light bar bridge is heard from.
* Refused: three amber flashes when a controller that isn't allowed tried to wake the PC. The
  bar has no power while the PC is off, so they are kept and shown if the PC is switched on
  within refused_memory.
* Failed boot: a red pulse when nothing has come from the PC's bridge boot_timeout after the PC
  was switched on. Only on PCs that have run the bridge before. Ends when the bridge is heard from
  or the PC goes off.

* Looks: chosen in Home Assistant, one each for when the PC powers on, wakes, powers off and goes to
  sleep (light.py). The first two show until the PC's bridge is heard from, in place of the blue
  pulse; the last two from the bridge's warning until the bar loses power.

They are drawn straight to the strip, over whatever the light shows, so the light entity (and
its mirror of Steam in Home Assistant) is not touched. status_logic.h decides what to show.
"""

import esphome.codegen as cg
from esphome.components import light
from esphome.components.lightbar_link import LightbarLink
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_LIGHT_ID

CODEOWNERS = ["@matwithers"]
DEPENDENCIES = ["bar_effects", "light", "lightbar_link"]

CONF_LINK_ID = "link_id"
CONF_BOOT_TIMEOUT = "boot_timeout"
CONF_WAKE_TIMEOUT = "wake_timeout"
CONF_REFUSED_MEMORY = "refused_memory"

bar_status_ns = cg.esphome_ns.namespace("bar_status")
BarStatus = bar_status_ns.class_("BarStatus", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(BarStatus),
        cv.Required(CONF_LIGHT_ID): cv.use_id(light.AddressableLightState),
        cv.Required(CONF_LINK_ID): cv.use_id(LightbarLink),
        cv.Optional(CONF_BOOT_TIMEOUT, default="180s"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_WAKE_TIMEOUT, default="60s"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_REFUSED_MEMORY, default="2min"): cv.positive_time_period_milliseconds,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_light(await cg.get_variable(config[CONF_LIGHT_ID])))
    cg.add(var.set_link(await cg.get_variable(config[CONF_LINK_ID])))
    cg.add(var.set_boot_timeout(config[CONF_BOOT_TIMEOUT]))
    cg.add(var.set_wake_timeout(config[CONF_WAKE_TIMEOUT]))
    cg.add(var.set_refused_memory(config[CONF_REFUSED_MEMORY]))
