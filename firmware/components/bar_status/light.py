# SPDX-License-Identifier: GPL-3.0-or-later
"""A light bar look for one of the PC's changes of state (powering on or off, sleep, wake).

It is a light only so that Home Assistant offers its usual colour, brightness and effect controls
for it; it has no output of its own. On = bar_status shows this look on the bar at that moment,
off = no look. The effects are bar_effects' styles.
"""

import esphome.codegen as cg
from esphome.components import light
import esphome.config_validation as cv
from esphome.const import (
    CONF_EFFECTS,
    CONF_ID,
    CONF_LAMBDA,
    CONF_NAME,
    CONF_OUTPUT_ID,
    CONF_UPDATE_INTERVAL,
)
from esphome.core import Lambda

from . import BarStatus, bar_status_ns

DEPENDENCIES = ["bar_status"]

CONF_BAR_STATUS_ID = "bar_status_id"
CONF_MOMENT = "moment"

LookLight = bar_status_ns.class_("LookLight", light.LightOutput)
Anim = bar_status_ns.enum("Anim", is_class=True)

MOMENTS = {
    "power_on": Anim.LOOK_POWER_ON,
    "power_off": Anim.LOOK_POWER_OFF,
    "sleep": Anim.LOOK_SLEEP,
    "wake": Anim.LOOK_WAKE,
}

# In the order of bar_effects::Style: the light's effect number picks the style.
STYLES = [
    "Breathe",
    "Rainbow",
    "Patrol",
    "Color Wipe",
    "Twinkle",
    "Comet",
    "Heartbeat",
    "Reactor",
    "Lava Lamp",
    "Ember",
    "Aurora",
    "Ocean",
    "Synthwave",
]


def _add_styles(config):
    if CONF_EFFECTS in config:
        raise cv.Invalid("The effects are built in", path=[CONF_EFFECTS])
    config = config.copy()
    # Names for Home Assistant's list only: bar_status does the drawing.
    config[CONF_EFFECTS] = [
        {"lambda": {CONF_NAME: name, CONF_LAMBDA: Lambda(""), CONF_UPDATE_INTERVAL: "never"}}
        for name in STYLES
    ]
    return config


CONFIG_SCHEMA = cv.All(
    _add_styles,
    light.light_schema(LookLight, light.LightType.RGB).extend(
        {
            cv.GenerateID(CONF_BAR_STATUS_ID): cv.use_id(BarStatus),
            cv.Required(CONF_MOMENT): cv.enum(MOMENTS, lower=True),
        }
    ),
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_OUTPUT_ID])
    await light.register_light(var, config)
    parent = await cg.get_variable(config[CONF_BAR_STATUS_ID])
    state = await cg.get_variable(config[CONF_ID])
    cg.add(parent.set_look(config[CONF_MOMENT], state))
    cg.add(cg.RawStatement(
        f'static_assert(static_cast<int>(bar_effects::Style::COUNT) == {len(STYLES)}, "STYLES in bar_status/light.py");'
    ))
