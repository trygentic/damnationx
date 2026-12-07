include(Definitions)
include(functions/devilutionx_library)
include(functions/genex)

set(libdevilutionx_SRCS
  appfat.cpp
  automap.cpp
  capture.cpp
  cursor.cpp
  dead.cpp
  debug.cpp
  diablo.cpp
  diablo_msg.cpp
  doom.cpp
  gamemenu.cpp
  gmenu.cpp
  help.cpp
  hwcursor.cpp
  interfac.cpp
  inv.cpp
  loadsave.cpp
  menu.cpp
  minitext.cpp
  missiles.cpp
  movie.cpp
  msg.cpp
  nthread.cpp
  pfile.cpp
  plrmsg.cpp
  portal.cpp
  restrict.cpp
  sync.cpp
  survivors.cpp
  survivors_arsenal.cpp
  survivors_encircle.cpp
  survivors_progression.cpp
  usage_graphics.cpp
  usage_metrics.cpp
  tmsg.cpp
  towners.cpp
  track.cpp
  unrest_required.cpp

  controls/axis_direction.cpp
  controls/controller_motion.cpp
  controls/controller.cpp
  controls/devices/joystick.cpp
  controls/devices/kbcontroller.cpp
  controls/game_controls.cpp
  controls/keymapper.cpp
  controls/menu_controls.cpp
  controls/modifier_hints.cpp
  controls/plrctrls.cpp

  DiabloUI/button.cpp
  DiabloUI/credits.cpp
  DiabloUI/credits_lines.cpp
  DiabloUI/diabloui.cpp
  DiabloUI/dialogs.cpp
  DiabloUI/hero/selhero.cpp
  DiabloUI/mainmenu.cpp
  DiabloUI/multi/selconn.cpp
  DiabloUI/multi/selgame.cpp
  DiabloUI/progress.cpp
  DiabloUI/scrollbar.cpp
  DiabloUI/selok.cpp
  DiabloUI/selstart.cpp
  DiabloUI/selyesno.cpp
  DiabloUI/settingsmenu.cpp
  DiabloUI/support_lines.cpp
  DiabloUI/title.cpp

  dvlnet/abstract_net.cpp
  dvlnet/base.cpp
  dvlnet/cdwrap.cpp
  dvlnet/frame_queue.cpp
  dvlnet/loopback.cpp
  dvlnet/packet.cpp
  dvlnet/session.cpp
  dvlnet/async_session.cpp
  dvlnet/async_runtime.cpp
  dvlnet/async_hirelings.cpp
  dvlnet/host_actors.cpp

  engine/actor_position.cpp
  engine/animationinfo.cpp
  engine/backbuffer_state.cpp
  engine/dx.cpp
  engine/events.cpp
  engine/palette.cpp
  engine/sound_position.cpp

  fpv/fpv.cpp
  fpv/fpv_hud.cpp
  engine/trn.cpp

  engine/render/automap_render.cpp
  engine/render/hd_graphics.cpp
  engine/render/hd_items.cpp
  engine/render/hd_objects.cpp
  engine/render/hd_sprites.cpp
  engine/render/hd_sprites_monsters.cpp
  engine/render/hd_sprites_webgpu.cpp
  engine/render/hd_tiles.cpp
  engine/render/hd_tiles_webgpu.cpp
  engine/render/hd_ui.cpp
  engine/render/hd_ui_webgpu.cpp
  engine/render/scrollrt.cpp
  engine/render/ui_scale.cpp
  engine/render/webgpu_presenter.cpp

  render3d/skinned_renderer.cpp

  items/validation.cpp

  levels/setmaps.cpp
  levels/survivors_rolling_runtime.cpp
  levels/survivors_rolling_world.cpp
  levels/themes.cpp
  levels/tile_properties.cpp
  levels/town.cpp
  levels/trigs.cpp

  lua/autocomplete.cpp
  lua/lua_event.cpp
  lua/lua_global.cpp
  lua/modules/audio.cpp
  lua/modules/hellfire.cpp
  lua/modules/dev.cpp
  lua/modules/dev/display.cpp
  lua/modules/dev/items.cpp
  lua/modules/dev/level.cpp
  lua/modules/dev/level/map.cpp
  lua/modules/dev/level/warp.cpp
  lua/modules/dev/monsters.cpp
  lua/modules/dev/player.cpp
  lua/modules/dev/player/gold.cpp
  lua/modules/dev/player/spells.cpp
  lua/modules/dev/player/stats.cpp
  lua/modules/dev/quests.cpp
  lua/modules/dev/search.cpp
  lua/modules/dev/towners.cpp
  lua/modules/floatingnumbers.cpp
  lua/modules/i18n.cpp
  lua/modules/items.cpp
  lua/modules/log.cpp
  lua/modules/monsters.cpp
  lua/modules/player.cpp
  lua/modules/render.cpp
  lua/modules/system.cpp
  lua/modules/towners.cpp
  lua/repl.cpp

  monsters/validation.cpp

  panels/charpanel.cpp
  panels/console.cpp
  panels/info_box.cpp
  panels/mainpanel.cpp
  panels/partypanel.cpp
  panels/quest_log.cpp
  panels/spell_book.cpp
  panels/spell_icons.cpp
  panels/spell_list.cpp

  platform/locale.cpp

  players/validation.cpp

  portals/validation.cpp

  qol/autopickup.cpp
  qol/chatlog.cpp
  qol/floatingnumbers.cpp
  qol/itemlabels.cpp
  qol/monhealthbar.cpp
  qol/stash.cpp
  qol/visual_store.cpp
  qol/xpbar.cpp

  quests/validation.cpp

  storm/storm_net.cpp
  storm/storm_svid.cpp

  tables/misdat.cpp
  tables/townerdat.cpp

  utils/display.cpp
  utils/language.cpp
  utils/sdl_bilinear_scale.cpp
  utils/sdl_thread.cpp
  utils/surface_to_clx.cpp
  utils/timer.cpp

  # Runtime-neutral phase journal shared by Lua and the Wasm host.
  mods/wasm/phase_contract.cpp)

# These files are responsible for most of the runtime in Debug mode.
# Apply some optimizations to them even in Debug mode to get reasonable performance.
#
# They also perform better with -O2 rather than -O3 even in Release mode.
set(_optimize_in_debug_srcs
  engine/render/clx_render.cpp
  engine/render/dun_render.cpp
  engine/render/text_render.cpp
  utils/cel_to_clx.cpp
  utils/cl2_to_clx.cpp
  utils/pcx_to_clx.cpp)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set_source_files_properties(${_optimize_in_debug_srcs} PROPERTIES COMPILE_OPTIONS "-O2;--param=max-vartrack-size=900000000")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  set_source_files_properties(${_optimize_in_debug_srcs} PROPERTIES COMPILE_OPTIONS "-O2")
endif()

# We need to define all the object libraries first
# because our workaround for transitive dependency support
# requires targets to exist when calling `target_link_dependencies`
# (see object_libraries.cmake).

add_devilutionx_object_library(libdevilutionx_mod_identity
  mods/mod_identity.cpp
)
target_include_directories(libdevilutionx_mod_identity PRIVATE ${PROJECT_SOURCE_DIR}/3rdParty/PicoSHA2)
target_link_dependencies(libdevilutionx_mod_identity PUBLIC
  libdevilutionx_file_util
  libdevilutionx_ini
  libdevilutionx_log
  PRIVATE
  libdevilutionx_sdl2_to_1_2_backports
)

add_devilutionx_object_library(libdevilutionx_assets
  engine/assets.cpp
)
target_link_dependencies(libdevilutionx_assets PUBLIC
  DevilutionX::SDL
  tl
  libdevilutionx_headless_mode
  libdevilutionx_game_mode
  libdevilutionx_mod_identity
  libdevilutionx_mpq
  libdevilutionx_paths
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_strings
  ${DEVILUTIONX_PLATFORM_ASSETS_LINK_LIBRARIES}
)

add_devilutionx_object_library(libdevilutionx_cel_to_clx
  utils/cel_to_clx.cpp
)
target_link_dependencies(libdevilutionx_cel_to_clx
  PRIVATE
  libdevilutionx_endian_write
)

add_devilutionx_object_library(libdevilutionx_cl2_to_clx
  utils/cl2_to_clx.cpp
)
target_link_dependencies(libdevilutionx_cl2_to_clx
  PRIVATE
  libdevilutionx_endian_write
)

add_devilutionx_object_library(libdevilutionx_clx_normal_map
  engine/render/clx_normal_map.cpp
)
target_link_dependencies(libdevilutionx_clx_normal_map PUBLIC
  DevilutionX::SDL
  libdevilutionx_gbuffer
)

add_devilutionx_object_library(libdevilutionx_clx_render
  engine/render/clx_render.cpp
)
target_link_dependencies(libdevilutionx_clx_render PUBLIC
  DevilutionX::SDL
  libdevilutionx_clx_normal_map
  libdevilutionx_gbuffer
  libdevilutionx_light_render
  libdevilutionx_palette_blending
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_codec
  codec.cpp
  sha.cpp
)
target_link_dependencies(libdevilutionx_codec PRIVATE
  DevilutionX::SDL
  libdevilutionx_log
  libdevilutionx_sdl2_to_1_2_backports
)

add_devilutionx_object_library(libdevilutionx_control
  control/control_chat.cpp
  control/control_chat_commands.cpp
  control/control_flasks.cpp
  control/control_gold.cpp
  control/control_infobox.cpp
  control/control_panel.cpp
)
target_link_dependencies(libdevilutionx_control
  PUBLIC
  DevilutionX::SDL
  tl
  libdevilutionx_text_input
  PRIVATE
  libdevilutionx_clx_render
  libdevilutionx_control_mode
  libdevilutionx_format_int
  libdevilutionx_load_cel
  libdevilutionx_log
  libdevilutionx_options
  libdevilutionx_parse_int
  libdevilutionx_primitive_render
  libdevilutionx_quick_messages
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_controller_buttons
  controls/controller_buttons.cpp
)
target_link_dependencies(libdevilutionx_controller_buttons
  DevilutionX::SDL
)

add_devilutionx_object_library(libdevilutionx_control_mode
  controls/control_mode.cpp
)
target_link_dependencies(libdevilutionx_control_mode PUBLIC
  libdevilutionx_controller_buttons
)

add_devilutionx_object_library(libdevilutionx_padmapper
  controls/padmapper.cpp
)
target_link_dependencies(libdevilutionx_padmapper PUBLIC
  libdevilutionx_controller_buttons
  libdevilutionx_options
)

add_devilutionx_object_library(libdevilutionx_palette_kd_tree
  utils/palette_kd_tree.cpp
)
target_link_dependencies(libdevilutionx_palette_kd_tree PUBLIC
  DevilutionX::SDL
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_paths
  utils/paths.cpp
)
target_link_dependencies(libdevilutionx_paths PUBLIC
  DevilutionX::SDL
  libdevilutionx_file_util
  libdevilutionx_log
  PRIVATE
  libdevilutionx_sdl2_to_1_2_backports
)

add_devilutionx_object_library(libdevilutionx_pcx_to_clx
  utils/pcx_to_clx.cpp
)
target_link_dependencies(libdevilutionx_pcx_to_clx
  PUBLIC
  DevilutionX::SDL
  libdevilutionx_assets
  libdevilutionx_endian_write
)

add_devilutionx_object_library(libdevilutionx_primitive_render
  engine/render/primitive_render.cpp
)
target_link_dependencies(libdevilutionx_primitive_render
  PUBLIC
  libdevilutionx_gbuffer
  libdevilutionx_palette_blending
  libdevilutionx_surface
)

add_devilutionx_object_library(libdevilutionx_crawl
  crawl.cpp
)
target_link_dependencies(libdevilutionx_crawl PUBLIC
  tl
)

add_devilutionx_object_library(libdevilutionx_direction
  engine/direction.cpp
)

# HUD core (modules/hud, header-only): pointer ownership between the HUD and the 3D views (fpv/hud_bridge.hpp).
include(${PROJECT_SOURCE_DIR}/modules/hud/integration/devilutionx.cmake)

add_devilutionx_object_library(libdevilutionx_fpv_math
  fpv/fpv_math.cpp
  fpv/view_provider.cpp
)
target_link_dependencies(libdevilutionx_fpv_math PUBLIC
  diablo_hud::core
  libdevilutionx_direction
)

add_devilutionx_object_library(libdevilutionx_freeform_movement
  engine/freeform_movement.cpp
)
target_link_dependencies(libdevilutionx_freeform_movement PUBLIC
  libdevilutionx_direction
)

add_devilutionx_object_library(libdevilutionx_dun_render
  engine/render/dun_render.cpp
)
target_link_dependencies(libdevilutionx_dun_render
  PUBLIC
  DevilutionX::SDL
  libdevilutionx_gbuffer
  libdevilutionx_light_render
  libdevilutionx_surface
  libdevilutionx_palette_blending
  PRIVATE
  libdevilutionx_options
)

add_library(libdevilutionx_endian_write INTERFACE)
target_link_libraries(libdevilutionx_endian_write INTERFACE
  DevilutionX::SDL
)

# Surface::BlitFrom stamps the UI it blits as Unlit (SPEC §5.4), so the surface library carries the G-buffer planes.
add_devilutionx_object_library(libdevilutionx_surface
  engine/surface.cpp
)
target_link_dependencies(libdevilutionx_surface PUBLIC
  DevilutionX::SDL
  libdevilutionx_gbuffer
)

# Palette-free: gbuffer::CurrentPalette() is a pointer latched by LatchForFrame. Uses only the inline parts of
# engine/surface.hpp, so it does not link libdevilutionx_surface (which depends on it).
add_devilutionx_object_library(libdevilutionx_gbuffer
  engine/render/gbuffer.cpp
)
target_link_dependencies(libdevilutionx_gbuffer PUBLIC
  DevilutionX::SDL
)

# glTF loading and pose sampling of the skinned 3D warrior (cgltf), plus runtime spring bones; gltf_model_test,
# spring_bone_test.
add_devilutionx_object_library(libdevilutionx_gltf_model
  render3d/gltf_model.cpp
  render3d/spring_bone.cpp
  render3d/static_mesh.cpp
)
target_link_dependencies(libdevilutionx_gltf_model PUBLIC cgltf)

# Static mesh placement files (render3d/placement.hpp, docs/design/static-mesh-placement.md); placement_test.
add_devilutionx_object_library(libdevilutionx_placement
  render3d/placement.cpp
)

# Engine-independent HD sprite logic (index parser, frame selection, texture LRU, occlusion plane, the shared
# world-to-screen transform of the HD passes); hd_sprites_test, hd_view_transform_test.
add_devilutionx_object_library(libdevilutionx_hd_sprites_core
  engine/render/hd_items_core.cpp
  engine/render/hd_objects_core.cpp
  engine/render/hd_sprites_core.cpp
  engine/render/hd_sprites_monster_keys.cpp
  engine/render/hd_view_transform.cpp
)

# Engine-independent HD UI logic (hd/ui.txt parser, sprite registry, off-screen content, layer plane, TRN tables);
# hd_ui_test.
add_devilutionx_object_library(libdevilutionx_hd_ui_core
  engine/render/hd_ui_core.cpp
)

# Engine-independent HD tile logic (hd/tiles-<tileset>.txt parser, dynamic write plane); hd_tiles_test.
add_devilutionx_object_library(libdevilutionx_hd_tiles_core
  engine/render/hd_tiles_core.cpp
)

add_devilutionx_object_library(libdevilutionx_hybrid_reference
  engine/render/hybrid_reference.cpp
)

add_devilutionx_object_library(libdevilutionx_file_util
  utils/file_util.cpp
)
target_link_dependencies(libdevilutionx_file_util PRIVATE
  DevilutionX::SDL
  libdevilutionx_log
  libdevilutionx_sdl2_to_1_2_backports
  ${DEVILUTIONX_PLATFORM_FILE_UTIL_LINK_LIBRARIES}
)

add_devilutionx_object_library(libdevilutionx_format_int
  utils/format_int.cpp
)
target_link_dependencies(libdevilutionx_format_int PUBLIC
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_game_mode
  game_mode.cpp
)
target_link_dependencies(libdevilutionx_game_mode PRIVATE
  tl
  magic_enum::magic_enum
  libdevilutionx_options
)

add_devilutionx_object_library(libdevilutionx_dun_tile_data
  levels/dun_tile_data.cpp
  levels/reencode_dun_cels.cpp
)
target_link_dependencies(libdevilutionx_dun_tile_data PUBLIC
  tl
  unordered_dense::unordered_dense
  libdevilutionx_assets
  # clx_sprite.hpp's Owned* destructors call clx_normal_map::EvictNormalPlanes.
  libdevilutionx_clx_normal_map
  PRIVATE
  libdevilutionx_format_int
  libdevilutionx_sdl2_to_1_2_backports
)

# Reads the dun_tile_data globals only; must never link libdevilutionx_gendung (SPEC §8.1).
add_devilutionx_object_library(libdevilutionx_tile_geometry
  levels/tile_geometry.cpp
)
target_link_dependencies(libdevilutionx_tile_geometry PUBLIC
  libdevilutionx_dun_tile_data
)

add_devilutionx_object_library(libdevilutionx_parse_dungeon_type
  levels/parse_dungeon_type.cpp
)
target_link_dependencies(libdevilutionx_parse_dungeon_type PUBLIC
  tl
)

add_devilutionx_object_library(libdevilutionx_gendung
  levels/crypt.cpp
  levels/drlg_l1.cpp
  levels/drlg_l2.cpp
  levels/drlg_l3.cpp
  levels/drlg_l4.cpp
  levels/drlg_quests.cpp
  levels/gendung.cpp
)
target_link_dependencies(libdevilutionx_gendung
  PUBLIC
  DevilutionX::SDL
  tl
  libdevilutionx_assets
  libdevilutionx_dun_tile_data
  libdevilutionx_items
  libdevilutionx_questdat
  libdevilutionx_random
  PRIVATE
  libdevilutionx_level_objects
  libdevilutionx_format_int
)

add_devilutionx_object_library(libdevilutionx_headless_mode
  headless_mode.cpp
)

add_devilutionx_object_library(libdevilutionx_init
  init.cpp
)
target_link_dependencies(libdevilutionx_init PUBLIC
  magic_enum::magic_enum
  libdevilutionx_assets
  libdevilutionx_config
  libdevilutionx_mpq
  libdevilutionx_options
  PRIVATE
  libdevilutionx_sdl2_to_1_2_backports
)

add_devilutionx_object_library(libdevilutionx_load_cel
  engine/load_cel.cpp
)
target_link_dependencies(libdevilutionx_load_cel
  PUBLIC
  tl
  PRIVATE
  libdevilutionx_strings
)
if(SUPPORTS_MPQ)
  target_link_dependencies(libdevilutionx_load_cel PRIVATE
    libdevilutionx_mpq
    libdevilutionx_cel_to_clx
  )
else()
  target_link_dependencies(libdevilutionx_load_cel PRIVATE
    libdevilutionx_load_clx
  )
endif()

add_devilutionx_object_library(libdevilutionx_load_cl2
  engine/load_cl2.cpp
)
target_link_dependencies(libdevilutionx_load_cl2
  PUBLIC
  tl
  libdevilutionx_endian_write
  PRIVATE
  libdevilutionx_strings
)
if(SUPPORTS_MPQ)
  target_link_dependencies(libdevilutionx_load_cl2 PUBLIC
    libdevilutionx_mpq
    libdevilutionx_cl2_to_clx
  )
else()
  target_link_dependencies(libdevilutionx_load_cl2 PRIVATE
    libdevilutionx_load_clx
  )
endif()

add_devilutionx_object_library(libdevilutionx_load_clx
  engine/load_clx.cpp
)
target_link_dependencies(libdevilutionx_load_clx
  PUBLIC
  tl
  # clx_sprite.hpp's Owned* destructors call clx_normal_map::EvictNormalPlanes.
  libdevilutionx_clx_normal_map
  PRIVATE
  libdevilutionx_assets
  libdevilutionx_sdl2_to_1_2_backports
)

add_devilutionx_object_library(libdevilutionx_load_pcx
  engine/load_pcx.cpp
)
target_link_dependencies(libdevilutionx_load_pcx
  PRIVATE
  DevilutionX::SDL
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_log
  libdevilutionx_strings
)
if(SUPPORTS_MPQ)
  target_link_dependencies(libdevilutionx_load_pcx PUBLIC
    libdevilutionx_assets
    libdevilutionx_pcx_to_clx
  )
else()
  target_link_dependencies(libdevilutionx_load_pcx PRIVATE
    libdevilutionx_load_clx
  )
endif()

add_devilutionx_object_library(libdevilutionx_light_render
  engine/render/light_render.cpp
)

add_devilutionx_object_library(libdevilutionx_light_tables
  engine/light_tables.cpp
)
target_link_dependencies(libdevilutionx_light_tables PUBLIC
  libdevilutionx_dun_tile_data
)

add_devilutionx_object_library(libdevilutionx_lighting
  lighting.cpp
)
target_link_dependencies(libdevilutionx_lighting PUBLIC
  DevilutionX::SDL
  magic_enum::magic_enum
  tl
  unordered_dense::unordered_dense
  libdevilutionx_light_tables
  libdevilutionx_vision
)

add_devilutionx_object_library(libdevilutionx_logged_fstream
  utils/logged_fstream.cpp
)
target_link_dependencies(libdevilutionx_logged_fstream PUBLIC
  libdevilutionx_file_util
  libdevilutionx_log
)

add_devilutionx_object_library(libdevilutionx_items
  tables/itemdat.cpp
  items.cpp
)
target_link_dependencies(libdevilutionx_items
  PUBLIC
  DevilutionX::SDL
  sol2::sol2
  tl
  libdevilutionx_headless_mode
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_sound
  libdevilutionx_spells
  libdevilutionx_stores
  libdevilutionx_strings
  PRIVATE
  libdevilutionx_control
)

add_library(libdevilutionx_sheen_bidi INTERFACE)
target_include_directories(libdevilutionx_sheen_bidi INTERFACE
  ${PROJECT_SOURCE_DIR}/Source)
target_link_dependencies(libdevilutionx_sheen_bidi INTERFACE
  SheenBidi::SheenBidi
)

add_devilutionx_object_library(libdevilutionx_ini
  utils/ini.cpp
)
target_link_dependencies(libdevilutionx_ini PUBLIC
  tl
  unordered_dense::unordered_dense
  libdevilutionx_strings
  libdevilutionx_utf8
)

# We use an INTERFACE library rather than an OBJECT library
# because `libdevilutionx_log` does not have any sources.
add_library(libdevilutionx_log INTERFACE)
target_include_directories(libdevilutionx_log INTERFACE
  ${PROJECT_SOURCE_DIR}/Source)
target_link_libraries(libdevilutionx_log INTERFACE
  DevilutionX::SDL
)
target_sources(libdevilutionx_log INTERFACE $<TARGET_OBJECTS:libdevilutionx_strings>)

add_devilutionx_object_library(libdevilutionx_level_objects
  tables/objdat.cpp
  objects.cpp
)
target_link_dependencies(libdevilutionx_level_objects PUBLIC
  DevilutionX::SDL
  unordered_dense::unordered_dense
  tl
  libdevilutionx_direction
  libdevilutionx_headless_mode
  libdevilutionx_monster
  libdevilutionx_options
  libdevilutionx_player
  libdevilutionx_random
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_txtdata
  libdevilutionx_questdat
)

add_devilutionx_object_library(libdevilutionx_monster
  tables/monstdat.cpp
  monster.cpp
)
target_link_dependencies(libdevilutionx_monster
  PUBLIC
  DevilutionX::SDL
  magic_enum::magic_enum
  sol2::sol2
  tl
  unordered_dense::unordered_dense
  libdevilutionx_game_mode
  libdevilutionx_headless_mode
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_sound
  libdevilutionx_txtdata
  PRIVATE
  libdevilutionx_cl2_to_clx
  libdevilutionx_control
)

add_devilutionx_object_library(libdevilutionx_palette_blending
  utils/palette_blending.cpp
)
target_link_dependencies(libdevilutionx_palette_blending PUBLIC
  DevilutionX::SDL
  libdevilutionx_palette_kd_tree
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_hd_floor
  engine/render/hd_floor.cpp
)

add_devilutionx_object_library(libdevilutionx_parse_int
  utils/parse_int.cpp
)
target_link_dependencies(libdevilutionx_parse_int PUBLIC
  tl
)

# The Unrest launch token rule (utils/unrest_launch.hpp).
add_devilutionx_object_library(libdevilutionx_unrest_launch
  utils/unrest_launch.cpp
)
target_link_dependencies(libdevilutionx_unrest_launch PUBLIC
  libdevilutionx_file_util
)

if(SUPPORTS_MPQ)
  add_devilutionx_object_library(libdevilutionx_mpq
    mpq/mpq_common.cpp
    mpq/mpq_reader.cpp
    mpq/mpq_sdl_rwops.cpp
    mpq/mpq_writer.cpp
  )
  target_link_dependencies(libdevilutionx_mpq PUBLIC
    DevilutionX::SDL
    mpqfs::mpqfs
    tl
    libdevilutionx_file_util
    PRIVATE
    libdevilutionx_sdl2_to_1_2_backports
  )
else()
  add_library(libdevilutionx_mpq INTERFACE)
endif()

add_devilutionx_object_library(libdevilutionx_multiplayer
  multi.cpp
  pack.cpp
)
target_link_dependencies(libdevilutionx_multiplayer
  PUBLIC
  libdevilutionx_config
  libdevilutionx_items
  libdevilutionx_sdl2_to_1_2_backports
  PRIVATE
  libdevilutionx_game_mode
)

add_devilutionx_object_library(libdevilutionx_options
  options.cpp
)
target_link_dependencies(libdevilutionx_options PUBLIC
  DevilutionX::SDL
  magic_enum::magic_enum
  tl
  unordered_dense::unordered_dense
  libdevilutionx_controller_buttons
  libdevilutionx_control_mode
  libdevilutionx_logged_fstream
  libdevilutionx_quick_messages
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_strings
  libdevilutionx_ini
  PRIVATE
  # config.h: DEVILUTIONX_WEBGPU decides the visibility of the hybrid lighting options.
  libdevilutionx_config
)

add_devilutionx_object_library(libdevilutionx_pathfinding
  engine/path.cpp
)
target_link_dependencies(libdevilutionx_pathfinding PUBLIC
  tl
  libdevilutionx_crawl
  libdevilutionx_direction
)

if(SUPPORTS_MPQ OR NOT NONET)
  add_devilutionx_object_library(libdevilutionx_pkware_encrypt
    encrypt.cpp
  )
  target_link_dependencies(libdevilutionx_pkware_encrypt PUBLIC
    DevilutionX::SDL
    mpqfs::mpqfs
  )
else()
  add_library(libdevilutionx_pkware_encrypt INTERFACE)
endif()

add_devilutionx_object_library(libdevilutionx_player
  player.cpp
  tables/playerdat.cpp
)
target_link_dependencies(libdevilutionx_player
  PUBLIC
  DevilutionX::SDL
  magic_enum::magic_enum
  sol2::sol2
  tl
  unordered_dense::unordered_dense
  libdevilutionx_game_mode
  PRIVATE
  libdevilutionx_control
  libdevilutionx_load_cl2
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_questdat
  tables/questdat.cpp
)
target_link_dependencies(libdevilutionx_questdat PUBLIC
  tl
  libdevilutionx_dun_tile_data
  libdevilutionx_parse_dungeon_type
  PRIVATE
  magic_enum::magic_enum
  libdevilutionx_game_mode
  libdevilutionx_textdat
)

add_devilutionx_object_library(libdevilutionx_quests
  quests.cpp
)
target_link_dependencies(libdevilutionx_quests
  PUBLIC
  libdevilutionx_monster
  PRIVATE
  libdevilutionx_dun_tile_data
  libdevilutionx_gendung
  libdevilutionx_options
  libdevilutionx_questdat
  libdevilutionx_surface
  libdevilutionx_control
)

add_devilutionx_object_library(libdevilutionx_random
  engine/random.cpp
)

add_devilutionx_object_library(libdevilutionx_quick_messages
  quick_messages.cpp
)

add_devilutionx_object_library(libdevilutionx_spells
  tables/spelldat.cpp
  spells.cpp
)
target_link_dependencies(libdevilutionx_spells
  PUBLIC
  tl
  libdevilutionx_player
  libdevilutionx_txtdata
  PRIVATE
  libdevilutionx_control
)

add_devilutionx_object_library(libdevilutionx_text_input
  DiabloUI/text_input.cpp
)
target_link_dependencies(libdevilutionx_text_input
  PUBLIC
  DevilutionX::SDL
  libdevilutionx_utf8
  PRIVATE
  tl
  libdevilutionx_log
  libdevilutionx_parse_int
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_text_render
  engine/render/text_render.cpp
)
target_link_dependencies(libdevilutionx_text_render
  PUBLIC
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_surface
  PRIVATE
  unordered_dense::unordered_dense
  libdevilutionx_clx_render
  libdevilutionx_game_mode
  libdevilutionx_load_cel
  libdevilutionx_load_clx
  libdevilutionx_load_pcx
  libdevilutionx_log
  libdevilutionx_primitive_render
  libdevilutionx_ticks
  libdevilutionx_utf8
)

add_devilutionx_object_library(libdevilutionx_ticks
  engine/ticks.cpp
)
target_link_dependencies(libdevilutionx_ticks PRIVATE
  DevilutionX::SDL
)

add_devilutionx_object_library(libdevilutionx_parse_sfx_id
  parse_sfx_id.cpp
)
target_link_dependencies(libdevilutionx_parse_sfx_id PUBLIC
  magic_enum::magic_enum
  tl
)

add_devilutionx_object_library(libdevilutionx_textdat
  tables/textdat.cpp
)
target_link_dependencies(libdevilutionx_textdat PUBLIC
  magic_enum::magic_enum
  unordered_dense::unordered_dense
  libdevilutionx_parse_sfx_id
  libdevilutionx_txtdata
  PRIVATE
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_txtdata
  data/file.cpp
  data/parser.cpp
  data/record_reader.cpp
  data/value_reader.cpp
)
target_link_dependencies(libdevilutionx_txtdata PUBLIC
  tl
  libdevilutionx_assets
  libdevilutionx_parse_int
  libdevilutionx_strings
  PRIVATE
  libdevilutionx_sdl2_to_1_2_backports
)

add_devilutionx_object_library(libdevilutionx_utf8
  utils/utf8.cpp
)
target_link_dependencies(libdevilutionx_utf8 PUBLIC
  libdevilutionx_sheen_bidi
)

if(NOSOUND)
  add_devilutionx_object_library(libdevilutionx_sound
    effects_stubs.cpp
    engine/sound_stubs.cpp
  )
  target_link_dependencies(libdevilutionx_sound PUBLIC
    DevilutionX::SDL
    magic_enum::magic_enum
    tl
    unordered_dense::unordered_dense
    libdevilutionx_options
    libdevilutionx_random
    libdevilutionx_sdl2_to_1_2_backports
  )
else()
  add_devilutionx_object_library(libdevilutionx_sound
    effects.cpp
    engine/sound.cpp
    utils/soundsample.cpp
  )
  if(USE_SDL3)
    target_link_dependencies(libdevilutionx_sound PUBLIC
      SDL3_mixer::SDL3_mixer
    )
  else()
    target_sources(libdevilutionx_sound PRIVATE
      utils/push_aulib_decoder.cpp)
    target_link_dependencies(libdevilutionx_sound PUBLIC
      SDL_audiolib::SDL_audiolib
    )
  endif()
  target_link_dependencies(libdevilutionx_sound
    PUBLIC
    DevilutionX::SDL
    magic_enum::magic_enum
    tl
    unordered_dense::unordered_dense
    libdevilutionx_options
    libdevilutionx_random
    libdevilutionx_sdl2_to_1_2_backports
    PRIVATE
    libdevilutionx_game_mode
  )
endif()

add_devilutionx_object_library(libdevilutionx_stores
  stores.cpp
)
target_link_dependencies(libdevilutionx_stores PUBLIC
  DevilutionX::SDL
  tl
  libdevilutionx_clx_render
  libdevilutionx_control
  libdevilutionx_options
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_sound
  libdevilutionx_strings
)

add_devilutionx_object_library(libdevilutionx_strings
  utils/str_cat.cpp
  utils/str_case.cpp
)
target_link_dependencies(libdevilutionx_strings PRIVATE)

add_devilutionx_object_library(libdevilutionx_utils_console
  utils/console.cpp
)

add_devilutionx_object_library(libdevilutionx_vision
  vision.cpp
)
target_link_dependencies(libdevilutionx_vision PUBLIC
  tl
)

if(USE_SDL1)
  add_devilutionx_library(libdevilutionx_sdl2_to_1_2_backports STATIC
    utils/sdl2_to_1_2_backports.cpp
  )
  target_link_dependencies(libdevilutionx_sdl2_to_1_2_backports PRIVATE
    libdevilutionx_strings
    libdevilutionx_utils_console
  )
  if(APPLE)
    enable_language(OBJC)
    target_sources(libdevilutionx_sdl2_to_1_2_backports PRIVATE
      platform/macos_sdl1/SDL_filesystem.m)
    target_link_libraries(libdevilutionx_sdl2_to_1_2_backports PRIVATE
      "-framework Foundation")
  endif()
else()
  add_library(libdevilutionx_sdl2_to_1_2_backports INTERFACE)
endif()

if(IOS)
  list(APPEND libdevilutionx_SRCS platform/ios/ios_paths.m)
endif()

if(AMIGA AND NOT WARPOS)
  # Works around a missing `__cmpdf2` in the hard-float libgcc multilib.
  list(APPEND libdevilutionx_SRCS platform/amiga/cmpdf2.c)
  # Works around a missing `__xpg_strerror_r` under GCC 15's libstdc++.
  list(APPEND libdevilutionx_SRCS platform/amiga/strerror_r.c)
endif()

# WebGPU platform layer: the browser (Emdawnwebgpu) or the desktop (Dawn).
if(EMSCRIPTEN)
  list(APPEND libdevilutionx_SRCS
    engine/render/hd_sprites_loader_emscripten.cpp
    engine/render/webgpu_platform_emscripten.cpp)
else()
  list(APPEND libdevilutionx_SRCS
    engine/render/hd_sprites_loader_native.cpp
    engine/render/webgpu_platform_native.cpp)
endif()

# VR (xr/xr.hpp, docs/design/vr.md): OpenXR on Android (Quest) and Windows, WebXR in the browser.
if(DEVILUTIONX_XR)
  list(APPEND libdevilutionx_SRCS xr/xr_core.cpp)
  if(EMSCRIPTEN)
    list(APPEND libdevilutionx_SRCS xr/xr_webxr.cpp)
  elseif(ANDROID OR WIN32 OR (APPLE AND NOT IOS))
    list(APPEND libdevilutionx_SRCS
      xr/xr_openxr.cpp
      xr/xr_bridge_d3d11.cpp
      xr/xr_bridge_vulkan_android.cpp)
    if(APPLE)
      # macOS: OpenXR runtimes with XR_KHR_metal_enable (OXRSys streams to a Quest).
      enable_language(OBJCXX)
      list(APPEND libdevilutionx_SRCS xr/xr_bridge_metal.mm)
      set_source_files_properties(xr/xr_bridge_metal.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    endif()
  else()
    list(APPEND libdevilutionx_SRCS xr/xr_null.cpp)
  endif()
endif()

# First-person 3D world renderer (render3d/world_renderer.hpp).
list(APPEND libdevilutionx_SRCS
  render3d/placement_runtime.cpp
  render3d/static_mesh_renderer.cpp
  render3d/world_gpu.cpp
  render3d/world_level.cpp
  render3d/world_sprites.cpp)

if(DAMNATIONX_HOST_LIB)
  # Embedding API (host/host_api.hpp); the game files only call the hooks in host/host_hooks.hpp.
  list(APPEND libdevilutionx_SRCS
    host/host_api.cpp
    host/host_art.cpp
    host/host_hd.cpp
    host/host_input.cpp
    host/host_panels.cpp
    host/host_snapshot.cpp
    host/host_state.cpp
    host/host_runtime.cpp
    host/host_world.cpp)
endif()

if(NOT DISABLE_DEMOMODE)
  list(APPEND libdevilutionx_SRCS engine/demomode.cpp)
endif()

if(DAMNATION_DEBUG_BRIDGE)
  list(APPEND libdevilutionx_SRCS debug_bridge.cpp debug_headless.cpp)
  add_compile_definitions(DAMNATION_DEBUG_BRIDGE)
endif()

# The companions' Awaken bridge for release builds (awaken_bridge.hpp). Without networking it compiles to nothing.
list(APPEND libdevilutionx_SRCS awaken_bridge.cpp)

if(NOT NONET)
  if(DEVILUTIONX_LOBBY)
    list(APPEND libdevilutionx_SRCS
      dvlnet/lobby_api.cpp
      dvlnet/protocol_relay.cpp
      dvlnet/relay_socket.cpp
      dvlnet/webrtc_socket.cpp)
  endif()
  if(NOT DISABLE_TCP)
    list(APPEND libdevilutionx_SRCS
      dvlnet/tcp_client.cpp
      dvlnet/tcp_server.cpp)
  endif()
  if(NOT DISABLE_ZERO_TIER)
    list(APPEND libdevilutionx_SRCS
      dvlnet/protocol_zt.cpp
      dvlnet/zerotier_native.cpp
      dvlnet/zerotier_lwip.cpp)
  endif()
endif()

if(NOT USE_SDL1)
  list(APPEND libdevilutionx_SRCS
    controls/devices/game_controller.cpp
    controls/touch/event_handlers.cpp
    controls/touch/gamepad.cpp
    controls/touch/renderers.cpp)
endif()

if(DEVILUTIONX_TRAINER)
  list(APPEND libdevilutionx_SRCS
    lua/modules/dev/trainer.cpp
    lua/trainer_socket.cpp
  )
endif()

if(DISCORD_INTEGRATION)
  list(APPEND libdevilutionx_SRCS
    discord/discord.cpp
  )
endif()

if(SCREEN_READER_INTEGRATION)
  list(APPEND libdevilutionx_SRCS
    utils/screen_reader.cpp
  )
endif()

if(DEVILUTIONX_D2_SOUND_IMPORT)
  # The importer itself (d2sound_core) is a separate library; in the browser it runs in a worker.
  list(APPEND libdevilutionx_SRCS
    d2sound/d2sound_import.cpp
    d2sound/d2sound_ui.cpp
  )
endif()

if(DEVILUTIONX_SCREENSHOT_FORMAT STREQUAL DEVILUTIONX_SCREENSHOT_FORMAT_PCX)
  list(APPEND libdevilutionx_SRCS
    utils/surface_to_pcx.cpp
  )
endif()

if(DEVILUTIONX_SCREENSHOT_FORMAT STREQUAL DEVILUTIONX_SCREENSHOT_FORMAT_PNG)
  add_devilutionx_object_library(libdevilutionx_surface_to_png
    utils/surface_to_png.cpp
  )
  target_link_dependencies(libdevilutionx_surface_to_png
    PUBLIC
    DevilutionX::SDL
    tl
    libdevilutionx_surface
  )
  if(USE_SDL3)
    target_link_dependencies(libdevilutionx_surface_to_png PUBLIC SDL3_image::SDL3_image)
    target_compile_definitions(libdevilutionx_surface_to_png INTERFACE USE_SDL3)
  else()
    target_link_dependencies(libdevilutionx_surface_to_png PUBLIC SDL2::SDL2_image)
  endif()
endif()

add_devilutionx_object_library(libdevilutionx ${libdevilutionx_SRCS})

if(DAMNATION_DEBUG_BRIDGE AND WIN32)
  target_link_libraries(libdevilutionx PUBLIC ws2_32)
endif()
target_include_directories(libdevilutionx PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
# render3d/placement_runtime.cpp checks the sha256 pins of placed meshes.
target_include_directories(libdevilutionx PRIVATE ${PROJECT_SOURCE_DIR}/3rdParty/PicoSHA2)
target_link_dependencies(libdevilutionx PUBLIC
  DevilutionX::SDL
  ZLIB::ZLIB
  libdevilutionx_freeform_movement
  libdevilutionx_fpv_math
  libsmackerdec
  ${LUA_LIBRARIES}
  magic_enum::magic_enum
  sol2::sol2
  tl
  unordered_dense::unordered_dense
  libdevilutionx_assets
  libdevilutionx_clx_normal_map
  libdevilutionx_clx_render
  libdevilutionx_codec
  libdevilutionx_config
  libdevilutionx_control
  libdevilutionx_controller_buttons
  libdevilutionx_control_mode
  libdevilutionx_crawl
  libdevilutionx_direction
  libdevilutionx_dun_render
  libdevilutionx_sdl2_to_1_2_backports
  libdevilutionx_surface
  libdevilutionx_file_util
  libdevilutionx_format_int
  libdevilutionx_dun_tile_data
  libdevilutionx_game_mode
  libdevilutionx_gbuffer
  libdevilutionx_gendung
  libdevilutionx_gltf_model
  libdevilutionx_placement
  libdevilutionx_hd_floor
  libdevilutionx_hd_sprites_core
  libdevilutionx_hd_tiles_core
  libdevilutionx_hd_ui_core
  libdevilutionx_headless_mode
  libdevilutionx_hybrid_reference
  libdevilutionx_ini
  libdevilutionx_init
  libdevilutionx_items
  libdevilutionx_level_objects
  libdevilutionx_light_render
  libdevilutionx_light_tables
  libdevilutionx_lighting
  libdevilutionx_monster
  libdevilutionx_mpq
  libdevilutionx_multiplayer
  libdevilutionx_options
  libdevilutionx_padmapper
  libdevilutionx_palette_blending
  libdevilutionx_parse_dungeon_type
  libdevilutionx_parse_int
  libdevilutionx_parse_sfx_id
  libdevilutionx_pathfinding
  libdevilutionx_questdat
  libdevilutionx_textdat
  libdevilutionx_pkware_encrypt
  libdevilutionx_player
  libdevilutionx_primitive_render
  libdevilutionx_quests
  libdevilutionx_quick_messages
  libdevilutionx_random
  libdevilutionx_sound
  libdevilutionx_spells
  libdevilutionx_stores
  libdevilutionx_strings
  libdevilutionx_text_input
  libdevilutionx_text_render
  libdevilutionx_tile_geometry
  libdevilutionx_txtdata
  libdevilutionx_ticks
  libdevilutionx_unrest_launch
  libdevilutionx_utf8
  libdevilutionx_utils_console
)
if(DAMNATION_REQUIRE_UNREST)
  # Only this file reads the option, so switching it rebuilds one file.
  set_source_files_properties(unrest_required.cpp PROPERTIES COMPILE_DEFINITIONS DAMNATION_REQUIRE_UNREST)
endif()
if(DEVILUTIONX_SCREENSHOT_FORMAT STREQUAL DEVILUTIONX_SCREENSHOT_FORMAT_PNG)
  target_link_dependencies(libdevilutionx PUBLIC libdevilutionx_surface_to_png)
endif()

if(DX_NATIVE_COMPANION_VOICE)
  function(dx_add_whisper)
    set(BUILD_SHARED_LIBS OFF)
    set(WHISPER_BUILD_EXAMPLES OFF)
    set(WHISPER_BUILD_TESTS OFF)
    set(WHISPER_BUILD_SERVER OFF)
    set(GGML_NATIVE OFF)
    set(GGML_CCACHE OFF)
    set(GGML_METAL OFF)
    add_subdirectory("${DX_WHISPER_SOURCE}" "${CMAKE_BINARY_DIR}/dx-whisper" EXCLUDE_FROM_ALL)
  endfunction()
  dx_add_whisper()
  target_sources(libdevilutionx PRIVATE solo_voice.cpp)
  target_compile_definitions(libdevilutionx PRIVATE DX_NATIVE_COMPANION_VOICE)
  target_compile_definitions(libdevilutionx_init PRIVATE DX_NATIVE_COMPANION_VOICE)
  target_link_libraries(libdevilutionx PRIVATE whisper)
endif()

# Use file GENERATE instead of configure_file because configure_file
# does not support generator expressions.
get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
add_library(libdevilutionx_config INTERFACE)
if(is_multi_config)
  set(CONFIG_PATH $<CONFIG>/config.h)
  target_include_directories(libdevilutionx_config INTERFACE ${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>)
else()
  set(CONFIG_PATH config.h)
  target_include_directories(libdevilutionx_config INTERFACE ${CMAKE_CURRENT_BINARY_DIR})
endif()
file(GENERATE OUTPUT ${CONFIG_PATH} CONTENT
"#pragma once
#define PROJECT_NAME \"${PROJECT_NAME}\"
#define PROJECT_VERSION \"${PROJECT_VERSION_WITH_SUFFIX}\"
#define PROJECT_VERSION_MAJOR ${PROJECT_VERSION_MAJOR}
#define PROJECT_VERSION_MINOR ${PROJECT_VERSION_MINOR}
#define PROJECT_VERSION_PATCH ${PROJECT_VERSION_PATCH}
#define DEVILUTIONX_WEBGPU $<BOOL:${DEVILUTIONX_WEBGPU}>
#define DEVILUTIONX_XR $<BOOL:${DEVILUTIONX_XR}>
")

if(DEVILUTIONX_D2_SOUND_IMPORT)
  # The engine-independent part of the Diablo II sound importer (see d2sound/d2sound_core.hpp).
  add_library(d2sound_core STATIC
    d2sound/d2_mpq.cpp
    d2sound/d2sound_core.cpp
  )
  target_include_directories(d2sound_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(d2sound_core PRIVATE casclib stormlib_codecs ZLIB::ZLIB)
  if(EMSCRIPTEN)
    # The game can't read the user's install folder in the browser: the page runs the importer in
    # a Web Worker that reads the chosen files in place (WORKERFS). See d2sound/d2sound_web_worker.cpp.
    add_executable(d2sound_importer d2sound/d2sound_web_worker.cpp)
    target_link_libraries(d2sound_importer PRIVATE d2sound_core)
    set_target_properties(d2sound_importer PROPERTIES
      OUTPUT_NAME d2sound-importer
      RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
      LINK_DEPENDS ${PROJECT_SOURCE_DIR}/Packaging/emscripten/d2sound-worker-pre.js)
    target_link_options(d2sound_importer PRIVATE
      --no-entry
      -sENVIRONMENT=worker
      -lworkerfs.js
      -sFORCE_FILESYSTEM=1
      -sALLOW_MEMORY_GROWTH=1
      -sEXPORTED_RUNTIME_METHODS=FS,ccall,UTF8ToString
      "SHELL:--pre-js ${PROJECT_SOURCE_DIR}/Packaging/emscripten/d2sound-worker-pre.js"
    )
  else()
    target_link_libraries(libdevilutionx PRIVATE d2sound_core)
  endif()
endif()

if(DISCORD_INTEGRATION)
  target_compile_definitions(libdevilutionx PRIVATE DISCORD)
  target_link_libraries(libdevilutionx PRIVATE discord discord_game_sdk)
endif()

if(SCREEN_READER_INTEGRATION)
  if(WIN32)
    target_compile_definitions(libdevilutionx PRIVATE Tolk)
    target_link_libraries(libdevilutionx PUBLIC Tolk)
  else()
    target_include_directories(libdevilutionx PUBLIC ${Speechd_INCLUDE_DIRS})
    target_link_libraries(libdevilutionx PUBLIC speechd)
  endif()
endif()

if(USE_SDL1)
  # No need for SDL_image
elseif(USE_SDL3)
  target_link_libraries(libdevilutionx PUBLIC SDL3_image::SDL3_image)
else()
  target_link_libraries(libdevilutionx PUBLIC SDL2::SDL2_image)
endif()

if(NOT NONET)
  if(DEVILUTIONX_LOBBY)
    target_compile_definitions(libdevilutionx PRIVATE DEVILUTIONX_LOBBY "DEVILUTIONX_DEFAULT_LOBBY_ORIGIN=\"${DEVILUTIONX_DEFAULT_LOBBY_ORIGIN}\"")
    if(NOT EMSCRIPTEN)
      option(DAMNATION_NATIVE_WEBRTC "Enable native WebRTC with libdatachannel" OFF)
      if(DAMNATION_NATIVE_WEBRTC)
        include(FetchContent)
        set(NO_MEDIA ON CACHE BOOL "" FORCE)
        set(NO_WEBSOCKET ON CACHE BOOL "" FORCE)
        set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
        set(NO_TESTS ON CACHE BOOL "" FORCE)
        FetchContent_Declare(datachannel
          GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
          GIT_TAG c7428680803bf3f2a629a83081bf231a5e5600bd)
        FetchContent_MakeAvailable(datachannel)
        target_link_libraries(libdevilutionx PUBLIC datachannel-static)
        target_compile_definitions(libdevilutionx PRIVATE DAMNATION_NATIVE_WEBRTC)
      endif()
      file(READ "${CMAKE_CURRENT_SOURCE_DIR}/dvlnet/lobby_ca.pem" DEVILUTIONX_LOBBY_CA_PEM)
      # Keep each PEM as its own literal for MSVC's string-size limit.
      string(REGEX MATCHALL "-----BEGIN CERTIFICATE-----[^-]+-----END CERTIFICATE-----" _lobby_ca_certs "${DEVILUTIONX_LOBBY_CA_PEM}")
      set(DEVILUTIONX_LOBBY_CA_CERTIFICATES "")
      foreach(_cert IN LISTS _lobby_ca_certs)
        string(APPEND DEVILUTIONX_LOBBY_CA_CERTIFICATES "R\"DXCA(${_cert})DXCA\",\n")
      endforeach()
      configure_file(dvlnet/lobby_ca.h.in "${CMAKE_CURRENT_BINARY_DIR}/lobby_ca.h" @ONLY)
      target_include_directories(libdevilutionx PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
      if(DEVILUTIONX_BOOST_INCLUDE_DIR)
        if(NOT EXISTS "${DEVILUTIONX_BOOST_INCLUDE_DIR}/boost/asio.hpp")
          message(FATAL_ERROR "DEVILUTIONX_BOOST_INCLUDE_DIR must contain Boost headers")
        endif()
        add_library(damnationx_boost_headers INTERFACE)
        target_include_directories(damnationx_boost_headers INTERFACE "${DEVILUTIONX_BOOST_INCLUDE_DIR}")
        add_library(Boost::headers ALIAS damnationx_boost_headers)
      else()
        find_package(Boost REQUIRED)
      endif()
      if(ANDROID AND DEVILUTIONX_ANDROID_OPENSSL_ROOT)
        set(OPENSSL_ROOT_DIR "${DEVILUTIONX_ANDROID_OPENSSL_ROOT}/${ANDROID_ABI}")
        set(OPENSSL_INCLUDE_DIR "${OPENSSL_ROOT_DIR}/include")
        set(OPENSSL_SSL_LIBRARY "${OPENSSL_ROOT_DIR}/lib/libssl.a")
        set(OPENSSL_CRYPTO_LIBRARY "${OPENSSL_ROOT_DIR}/lib/libcrypto.a")
      endif()
      if(DAMNATIONX_HOST_LIB AND NOT DEFINED OPENSSL_USE_STATIC_LIBS)
        # Host packages ship one executable; a static OpenSSL adds no dylib to sign or notarize.
        set(OPENSSL_USE_STATIC_LIBS ON)
      endif()
      # Package-manager upgrades delete the cached Cellar paths; FindOpenSSL then reports
      # success without creating its imported targets.
      foreach(_openssl_cache_var IN ITEMS OPENSSL_SSL_LIBRARY OPENSSL_CRYPTO_LIBRARY OPENSSL_INCLUDE_DIR
                                          pkgcfg_lib__OPENSSL_ssl pkgcfg_lib__OPENSSL_crypto)
        if(${_openssl_cache_var} AND NOT EXISTS "${${_openssl_cache_var}}")
          unset(${_openssl_cache_var} CACHE)
        endif()
      endforeach()
      # Without components FindOpenSSL only requires the crypto path to be set, not to exist,
      # and silently skips OpenSSL::SSL when libssl is missing.
      find_package(OpenSSL REQUIRED COMPONENTS SSL Crypto)
      if(DAMNATIONX_HOST_LIB)
        # The host link manifest is written from the top directory; imported targets are directory-scoped.
        set_target_properties(OpenSSL::SSL OpenSSL::Crypto PROPERTIES IMPORTED_GLOBAL TRUE)
        if(TARGET Boost::headers AND NOT DEVILUTIONX_BOOST_INCLUDE_DIR)
          set_target_properties(Boost::headers PROPERTIES IMPORTED_GLOBAL TRUE)
        endif()
      endif()
      target_link_libraries(libdevilutionx PUBLIC Boost::headers OpenSSL::SSL OpenSSL::Crypto)
    endif()
  endif()
  if(NOT DISABLE_TCP)
    target_link_libraries(libdevilutionx PUBLIC asio)
  endif()
  if(PACKET_ENCRYPTION)
    target_link_libraries(libdevilutionx PUBLIC sodium)
  endif()
endif()

if(NOT NOSOUND AND NOT USE_SDL3)
  target_link_libraries(libdevilutionx PUBLIC SDL_audiolib::SDL_audiolib)
endif()

if(NOT NONET AND NOT DISABLE_ZERO_TIER)
  if(NOT ANDROID)
    target_link_libraries(libdevilutionx PUBLIC zt-static)
  else()
    target_link_libraries(libdevilutionx PUBLIC zt-shared)
  endif()
endif()

foreach(path ${DEVILUTIONX_PLATFORM_SUBDIRECTORIES})
  add_subdirectory(${path})
endforeach()

target_link_dependencies(libdevilutionx PUBLIC ${DEVILUTIONX_PLATFORM_LINK_LIBRARIES})

if(DEVILUTIONX_WEBGPU AND NOT EMSCRIPTEN)
  # CMake/Dawn.cmake: native Dawn and the HD art decoders.
  target_link_libraries(libdevilutionx PUBLIC dawn::webgpu_dawn PNG::PNG WebP::webpdecoder)
endif()

if(DEVILUTIONX_XR AND (ANDROID OR WIN32 OR (APPLE AND NOT IOS)))
  include(OpenXR)
  devilutionx_link_openxr(libdevilutionx)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
  if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9 AND NOT AMIGA)
    target_link_libraries(libdevilutionx PUBLIC stdc++fs)
  endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  # Assumes libc++ (clang) is used rather than libstdc++ (gcc).
  # This is not always true but these are ancient clang versions anyway.
  if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 7)
    target_link_libraries(libdevilutionx PUBLIC c++experimental)
  elseif(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    target_link_libraries(libdevilutionx PUBLIC c++fs)
  endif()
endif()
