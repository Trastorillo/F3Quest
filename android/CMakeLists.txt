# Parte nativa del APK: OpenXR (cargador de Khronos, Apache 2.0) + OpenGL ES 3
set(OPENXR_DIR ${CMAKE_SOURCE_DIR}/third_party/openxr_loader_1.1.63)

add_library(openxr_loader SHARED IMPORTED)
set_target_properties(openxr_loader PROPERTIES
    IMPORTED_LOCATION ${OPENXR_DIR}/jni/arm64-v8a/libopenxr_loader.so
    INTERFACE_INCLUDE_DIRECTORIES ${OPENXR_DIR}/prefab/modules/headers/include)

add_library(native_app_glue STATIC ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
target_include_directories(native_app_glue PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)
set_target_properties(native_app_glue PROPERTIES LINKER_LANGUAGE C)

add_library(f3quest SHARED main.cpp extra_refs.cpp hand_input.cpp pipboy.cpp audio_android.cpp vr_text.cpp menu_box.cpp game_vr.cpp)
target_link_libraries(f3quest PRIVATE f3data f3audio native_app_glue openxr_loader EGL GLESv3 aaudio android log)
# Versión y commit para el registro de la sesión (los pasa tools/build_apk.py)
if(F3_COMMIT)
    set_source_files_properties(main.cpp PROPERTIES COMPILE_DEFINITIONS "F3_COMMIT=\"${F3_COMMIT}\";F3_VERSION=\"${F3_VERSION}\"")
endif()
# Servidor de salas del cooperativo por internet (servidor/direccion.txt). Vacío: solo la red local
target_compile_definitions(f3quest PRIVATE F3_RELAY="${F3_RELAY}")
# ANativeActivity_onCreate tiene que quedar exportada aunque nadie la llame desde C
target_link_options(f3quest PRIVATE -u ANativeActivity_onCreate)

# Exteriores (terreno, celdas alrededor del jugador)
target_sources(f3quest PRIVATE exterior_gl.cpp fx_gl.cpp magic_gl.cpp)
# SpaceWarp: profundidad y movimiento para que las gafas calculen la mitad de los fotogramas
target_sources(f3quest PRIVATE space_warp.cpp stereo.cpp scope_gl.cpp)
# Sombras del sol (modo Quality)
target_sources(f3quest PRIVATE sun_gl.cpp)

# Combate en las gafas (fogonazos, impactos, destello rojo, sonidos y vibración del combate)
target_sources(f3quest PRIVATE combat_vr.cpp)
# Vídeos (Data/Video/*.bik) con FFmpeg, solo Bink (LGPL, bibliotecas compartidas: third_party/ffmpeg_7.1.1_bink)
set(FFMPEG_DIR ${CMAKE_SOURCE_DIR}/third_party/ffmpeg_7.1.1_bink)
foreach(lib avutil avcodec avformat)
    add_library(ff_${lib} SHARED IMPORTED)
    set_target_properties(ff_${lib} PROPERTIES IMPORTED_LOCATION ${FFMPEG_DIR}/lib/arm64-v8a/lib${lib}.so
        INTERFACE_INCLUDE_DIRECTORIES ${FFMPEG_DIR}/include)
endforeach()
target_sources(f3quest PRIVATE bink_video.cpp video_vr.cpp title_menu_vr.cpp)
target_sources(f3quest PRIVATE title_screen.cpp title_gl.cpp load_screen_vr.cpp)
target_link_libraries(f3quest PRIVATE ff_avformat ff_avcodec ff_avutil)
# Editor de cara (ShowRaceMenu) con la vista previa de la cabeza
target_sources(f3quest PRIVATE race_menu.cpp)
# Cooperativo, fase 1: el otro jugador
target_sources(f3quest PRIVATE remote_player.cpp relay_android.cpp world_radio.cpp)
# Brújula del visor
target_sources(f3quest PRIVATE compass_vr.cpp)
# Láser de los menús y pistas de los gestos, sin mandos
target_sources(f3quest PRIVATE pointer_vr.cpp hand_hints_vr.cpp)
# Gestos de la cara (parpadeo, mirada, labios con la voz)
target_sources(f3quest PRIVATE face_anim_vr.cpp)
# Prueba de los vídeos desde adb (no va en el APK): cmake --build build-android/native --target f3videotest
add_executable(f3videotest EXCLUDE_FROM_ALL video_test.cpp bink_video.cpp)
target_link_libraries(f3videotest PRIVATE ff_avformat ff_avcodec ff_avutil)
