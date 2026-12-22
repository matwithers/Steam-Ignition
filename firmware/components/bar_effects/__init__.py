# SPDX-License-Identifier: GPL-3.0-or-later
"""bar_effects: light bar effects run from Home Assistant, all following one speed setting.

Steam's kinds of effect (breathe, rainbow, patrol) and some of our own. They take the light's
colour, or bring their own colours, and its brightness. effects.h draws them and has no ESPHome in
it, so it can be tested on a PC.

Use it from addressable_lambda light effects:
    lambda: id(bar_fx).render(it, bar_effects::Style::COMET, current_color);
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@matwithers"]
DEPENDENCIES = ["light"]

bar_effects_ns = cg.esphome_ns.namespace("bar_effects")
BarEffects = bar_effects_ns.class_("BarEffects")

CONFIG_SCHEMA = cv.Schema({cv.GenerateID(): cv.declare_id(BarEffects)})


async def to_code(config):
    cg.new_Pvariable(config[CONF_ID])
