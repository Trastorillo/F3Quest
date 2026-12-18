# Parte nativa del APK: OpenXR (cargador de Khronos, Apache 2.0) + OpenGL ES 3
set(OPENXR_DIR ${CMAKE_SOURCE_DIR}/third_party/openxr_loader_1.1.63)

add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES
    IMPORTED_LOCATION ${OPENXR_DIR}/jni/arm64-v8a/libopenxr_loader.so
    INTERFACE_INCLUDE_DIRECTORIES ${OPENXR_DIR}/prefab/modules/headers/include)

add_library(native_app_glue STATIC ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
target_include_directories(native_app_glue PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)
set_target_properties(native_app_glue PROPERTIES LINKER_LANGUAGE C)

add_library(f3quest SHARED main.cpp extra_refs.cpp pipboy.cpp audio_android.cpp vr_text.cpp game_vr.cpp)
target_link_libraries(f3quest PRIVATE f3data f3audio native_app_glue openxr_loader EGL GLESv3 aaudio android log)
# ANativeActivity_onCreate tiene que quedar exportada aunque nadie la llame desde C
target_link_options(f3quest PRIVATE -u ANativeActivity_onCreate)

# Exteriores (terreno, celdas alrededor del jugador)
target_sources(f3quest PRIVATE exterior_gl.cpp)

# Combate en las gafas (fogonazos, impactos, destello rojo, sonidos y vibración del combate)
target_sources(f3quest PRIVATE combat_vr.cpp)
# Editor de cara (ShowRaceMenu) con la vista previa de la cabeza
target_sources(f3quest PRIVATE race_menu.cpp)
# Gestos de la cara (parpadeo, mirada, labios con la voz)
target_sources(f3quest PRIVATE face_anim_vr.cpp)
