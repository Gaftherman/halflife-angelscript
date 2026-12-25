#pragma once

namespace hl::scripting {

struct ScriptSkillData {
#define HL_SKILL_INT(fieldName, defaultVal) int fieldName = defaultVal;
#define HL_SKILL_FLOAT(fieldName, defaultVal) float fieldName = defaultVal;
#include "scripting/hl1/hl1_skill_fields.def"
};

} // namespace hl::scripting
