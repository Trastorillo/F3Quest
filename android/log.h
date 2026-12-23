// Registro: todo va al de Android (logcat) y, además, al fichero de la sesión (data/session_log.h).
//   F3LOG       a los dos
//   F3LOG_ONLY  solo a logcat: diálogos, menús, cara y nombre del jugador, y lo que se repite mucho
#pragma once
#include <android/log.h>

#include <cstdarg>
#include <cstdio>

#include "data/session_log.h"

__attribute__((format(printf, 2, 3))) inline void f3log(int priority, const char* format, ...) {
    char text[1024];  // lo mismo que cabe en una línea de logcat
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    __android_log_write(priority, "F3Quest", text);
    f3::SessionLog::get().line(priority >= ANDROID_LOG_ERROR ? 'E' : priority == ANDROID_LOG_WARN ? 'W' : 'I', text);
}
#define F3LOG(priority, ...) f3log(priority, __VA_ARGS__)
#define F3LOG_ONLY(...) __android_log_print(ANDROID_LOG_INFO, "F3Quest", __VA_ARGS__)
