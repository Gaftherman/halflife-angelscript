#pragma once

#ifndef HL_TEST_FEATURE_JIT_SHIM_H
#define HL_TEST_FEATURE_JIT_SHIM_H

#include <angelscript.h>

#ifdef __cplusplus
extern "C" asIScriptEngine* hl_test_feature_jit_create_engine(asDWORD version = ANGELSCRIPT_VERSION);
bool hl_test_feature_jit_validate_bytecode(asIScriptFunction* func, asBYTE* expect);
#define ValidateByteCode hl_test_feature_jit_validate_bytecode
#else
asIScriptEngine* hl_test_feature_jit_create_engine(asDWORD version);
#endif

#define asCreateScriptEngine hl_test_feature_jit_create_engine

#endif
