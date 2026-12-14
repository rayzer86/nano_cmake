#ifndef HOME_RAYZER_MIKE_NANO_SRC_LUA_BRIDGE_H
#define HOME_RAYZER_MIKE_NANO_SRC_LUA_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef ENABLE_LUA
void init_lua(void);
void close_lua(void);
const char *lua_get_custom_title(void);
bool lua_try_execute_key(const char *keystr);
bool lua_trigger_event(const char *event);
#else
static inline bool lua_trigger_event(const char *event) {
    (void)event;
    return true;
}
static inline void init_lua(void) {
}
static inline void close_lua(void) {
}
static inline const char *lua_get_custom_title(void) {
    return NULL;
}
static inline bool lua_try_execute_key(const char *keystr) {
    (void)keystr;
    return false;
}
#endif
#endif
