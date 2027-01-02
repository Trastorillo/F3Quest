cmake_minimum_required(VERSION 3.22)
project(f3quest C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Lectores de los datos del usuario: sin dependencias, compilan en PC y en Android.
add_library(f3data STATIC
    src/data/inflate.cpp
    src/data/bsa.cpp
    src/data/own_textures.cpp
    src/data/charset.cpp
    src/data/esm.cpp
    src/data/own_records.cpp
    src/data/game_files.cpp
    src/data/nif.cpp
    src/data/nif_fx.cpp
    src/data/nif_layers.cpp
    src/data/dds.cpp
    src/data/png.cpp
    src/data/session_log.cpp
    src/world/cabin_radio.cpp src/world/cabin_crew.cpp
    src/world/cell.cpp
    src/world/collision.cpp
    src/world/exterior_walk.cpp
    src/world/destruction.cpp
    src/world/occlusion.cpp
    src/world/door_anim.cpp
    src/world/actor.cpp
    src/world/idle.cpp
    src/world/furniture.cpp
    src/world/world_seat.cpp
    src/world/world_manners.cpp
    src/world/head_look.cpp
    src/world/facegen.cpp
    src/world/face_editor.cpp
    src/world/face_anim.cpp
    src/world/player_body.cpp
    src/world/free_hands.cpp src/world/hand_hints.cpp src/world/menu_pointer.cpp
    src/world/friend_body.cpp
    src/net/protocol.cpp
    src/net/pose_track.cpp
    src/net/link.cpp
    src/net/deal.cpp src/net/scene.cpp src/net/use.cpp src/net/party.cpp src/net/look.cpp
    src/net/udp.cpp
    src/net/voice.cpp
    src/net/relay.cpp
    src/net/public_list.cpp
    src/net/desk.cpp
    src/net/direct.cpp
    src/net/seal.cpp
    src/net/beacons.cpp
    src/world/help_signal.cpp src/world/campaign.cpp src/world/skip_vault.cpp src/world/friend_visit.cpp src/world/friend_items.cpp src/world/friend_use.cpp
    src/world/player_move.cpp
    src/world/eye_height.cpp
    src/world/exterior.cpp
    src/world/settle.cpp
    src/world/weather.cpp
    src/world/fx.cpp
    src/world/fx_burst.cpp
    src/world/ground_shadow.cpp
    src/world/sun_shadow.cpp
    src/world/halo.cpp
    src/world/combat_fx.cpp
    src/world/water.cpp
    src/world/skyline.cpp
    src/world/exposure.cpp
    src/world/spot.cpp
    src/world/origami.cpp
    src/world/roofs.cpp
    src/world/new_year_decor.cpp src/world/report.cpp
    src/world/wanderer.cpp src/world/vertibird.cpp src/world/vertibird_photo.cpp src/world/map_border.cpp
    src/world/whale.cpp
    src/world/quest.cpp
    src/script/script_data.cpp
    src/script/bytecode.cpp
    src/script/opcodes.cpp
    src/script/vm.cpp
    src/script/quest_runtime.cpp
    src/world/game_world.cpp
    src/world/savegame.cpp
    src/world/import_pc.cpp
    src/world/export_pc.cpp
    src/data/fos.cpp
    src/data/fos_write.cpp
    src/world/leveled.cpp
    src/world/magic_shader.cpp
    src/world/script_edits.cpp
    src/world/world_funcs.cpp
    src/world/world_sim.cpp
    src/world/companions.cpp
    src/world/navmesh.cpp
    src/world/player_stats.cpp
    src/world/inventory.cpp
    src/world/character.cpp
    src/world/character_effects.cpp
    src/world/character_crime.cpp
    src/world/world_crime.cpp
    src/world/world_doors.cpp
    src/world/effects.cpp
    src/world/player_menus.cpp src/world/goods_menus.cpp
    src/world/world_player.cpp
    src/world/char_menus.cpp
    src/world/pipboy_state.cpp
    src/world/pipboy_view.cpp
    src/world/pause_view.cpp
    src/world/compass.cpp
    src/world/text_depth.cpp
    src/world/bug_marks.cpp
    src/world/menu_place.cpp
    src/world/text_canvas.cpp
    src/world/hooks.cpp
    src/world/weapon.cpp
    src/world/combat_anim.cpp
    src/world/combat.cpp
    src/world/combat_ai.cpp
    src/world/combat_speed.cpp src/world/combat_water.cpp
    src/world/combat_items.cpp
    src/world/combat_visit.cpp
    src/world/combat_group.cpp
    src/world/combat_arms.cpp
    src/world/combat_terrain.cpp
    src/world/combat_body.cpp
    src/world/ragdoll.cpp
    src/world/loose.cpp
    src/world/vr_hands.cpp
    src/world/combat_ragdoll.cpp
    src/world/combat_vats.cpp
    src/world/combat_bullet.cpp
    src/world/vats_view.cpp
    src/world/ammo_label.cpp
    src/world/combat_objects.cpp src/world/combat_explosive.cpp
    src/world/detection.cpp
    src/world/menu_slides.cpp
    src/world/load_screens.cpp
    src/world/menu_font.cpp
    src/world/menu_tiles.cpp
    src/world/game_options.cpp)
target_include_directories(f3data PUBLIC src)
# Hilo de carga de los exteriores
find_package(Threads REQUIRED)
target_link_libraries(f3data PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(f3data PUBLIC ws2_32)  # src/net
endif()
if(MSVC)
    target_compile_options(f3data PRIVATE /W4 /utf-8)
    target_compile_definitions(f3data PUBLIC _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(f3data PRIVATE -Wall -Wextra)
endif()

# Sonido: decodificadores (WAV propio; OGG y MP3 con stb_vorbis y dr_mp3, de dominio público),
# mezclador con sonido 3D y lo que suena en cada celda.
add_library(f3audio STATIC
    src/audio/decode.cpp
    src/audio/mixer.cpp
    src/audio/soundscape.cpp)
target_link_libraries(f3audio PUBLIC f3data)
if(MSVC)
    target_compile_options(f3audio PRIVATE /W4 /utf-8)
else()
    target_compile_options(f3audio PRIVATE -Wall -Wextra)
    find_package(Threads REQUIRED)
    target_link_libraries(f3audio PUBLIC Threads::Threads)
endif()

if(ANDROID)
    add_subdirectory(android)
else()
    add_executable(f3info tools/f3info.cpp tools/preview.cpp tools/f3sound.cpp)
    target_link_libraries(f3info PRIVATE f3data f3audio)
    if(MSVC)
        target_compile_options(f3info PRIVATE /utf-8)
    endif()
endif()

# Órdenes de f3info para los exteriores
if(NOT ANDROID)
    target_sources(f3info PRIVATE tools/f3info_exterior.cpp tools/f3nieve.cpp tools/f3viajes.cpp tools/f3script.cpp tools/f3piloto.cpp tools/f3nav.cpp tools/f3idle.cpp tools/f3personaje.cpp tools/f3sistemas.cpp tools/f3combat.cpp tools/f3armas.cpp tools/f3info_facegen.cpp tools/f3companeros.cpp tools/f3caida.cpp tools/f3techos.cpp tools/f3depie.cpp tools/f3criaturas.cpp tools/f3correr.cpp tools/f3cruzar.cpp tools/f3rocas.cpp tools/f3baches.cpp tools/f3muros.cpp tools/f3rejas.cpp tools/f3palancas.cpp tools/f3texturas.cpp tools/f3cintas.cpp tools/f3papeles.cpp tools/f3cajas.cpp tools/f3objetivos.cpp tools/f3calcas.cpp tools/f3parpadeo.cpp tools/f3casquillos.cpp tools/f3aguas.cpp tools/f3ropa.cpp tools/f3aflote.cpp tools/f3cristales.cpp tools/f3nadan.cpp tools/f3puente.cpp tools/f3pipboy.cpp tools/f3pantallas.cpp tools/f3tienda.cpp tools/f3trato.cpp tools/f3asientos.cpp tools/f3terminales.cpp tools/f3ia.cpp tools/f3efectos.cpp tools/f3guardado.cpp tools/f3brujula.cpp tools/f3disparos.cpp tools/f3juguetes.cpp tools/f3manos.cpp tools/f3radio.cpp tools/f3minas.cpp tools/f3relieve.cpp tools/f3brillo.cpp tools/f3focos.cpp tools/f3origami.cpp tools/f3premio.cpp tools/f3vagabundo.cpp tools/f3ballena.cpp tools/f3peleas.cpp tools/f3torretas.cpp tools/f3testigos.cpp tools/f3billete.cpp tools/f3anchorage.cpp tools/f3batalla.cpp tools/f3gira.cpp tools/f3choque.cpp tools/f3avisos.cpp tools/f3refugio.cpp tools/f3sonda.cpp tools/f3anima.cpp tools/f3importa.cpp tools/f3exporta.cpp tools/f3registro.cpp tools/f3marcas.cpp tools/f3letreros.cpp tools/f3ruso.cpp tools/f3vats.cpp tools/f3punteria.cpp tools/f3dedos.cpp tools/f3libres.cpp tools/f3gestos.cpp tools/f3puntero.cpp tools/f3altura.cpp tools/f3pelo.cpp tools/f3pintado.cpp tools/f3suelo.cpp tools/f3jugador.cpp tools/f3empujar.cpp tools/f3red.cpp tools/f3baliza.cpp tools/f3visita.cpp tools/f3ventajas.cpp tools/f3botin.cpp tools/f3muertos.cpp tools/f3alcance.cpp tools/f3trampas.cpp tools/f3ojos.cpp tools/f3esqueletos.cpp tools/f3internet.cpp tools/f3cine.cpp tools/f3voz.cpp tools/f3tres.cpp tools/f3vertibird.cpp tools/f3misiones.cpp tools/f3recorridos.cpp tools/f3dlc.cpp tools/relay_pc.cpp)
    target_link_libraries(f3info PRIVATE winhttp)
    # Menú de inicio: el mismo de las gafas, con la parte de GPU hecha por software
    target_sources(f3info PRIVATE tools/f3menus.cpp tools/title_gl_pc.cpp android/title_menu_vr.cpp android/title_screen.cpp)
    target_sources(f3info PRIVATE tools/f3carga.cpp android/load_screen_vr.cpp)
    target_include_directories(f3info PRIVATE android third_party/openxr_loader_1.1.63/prefab/modules/headers/include)
endif()
