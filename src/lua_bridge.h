#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef ENABLE_LUA
void init_lua(void);
void close_lua(void);
const char *lua_get_custom_title(void);
bool lua_try_execute_key(const char *keystr);
#else
static inline void init_lua(void) {}
static inline void close_lua(void) {}
static inline const char *lua_get_custom_title(void) { return NULL; }
static inline bool lua_try_execute_key(const char *keystr) { (void)keystr; return false; }
#endif