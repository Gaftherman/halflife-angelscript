#pragma once

#if defined(__clang__) && defined(HL_AS_CODEGEN_PARSE)
#define AS_REFLECT_STR_(x) #x
#define AS_REFLECT_TAG_(tag, ...) [[clang::annotate(AS_REFLECT_STR_(tag(__VA_ARGS__)))]]
#define AS_CLASS(...) AS_REFLECT_TAG_(as_class, __VA_ARGS__)
#define AS_ENTITY(...) AS_REFLECT_TAG_(as_entity, __VA_ARGS__)
#define AS_METHOD(...) AS_REFLECT_TAG_(as_method, __VA_ARGS__)
#define AS_FIELD(...) AS_REFLECT_TAG_(as_field, __VA_ARGS__)
#define AS_ENUM(...) AS_REFLECT_TAG_(as_enum, __VA_ARGS__)
#define AS_STRUCT(...) AS_REFLECT_TAG_(as_struct, __VA_ARGS__)
#define AS_IGNORE() AS_REFLECT_TAG_(as_ignore)
#else
#define AS_CLASS(...)
#define AS_ENTITY(...)
#define AS_METHOD(...)
#define AS_FIELD(...)
#define AS_ENUM(...)
#define AS_STRUCT(...)
#define AS_IGNORE()
#endif
