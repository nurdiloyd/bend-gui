# BendGUI - an immediate mode GUI on OpenGL and GLFW. It depends on nothing
# else, never on the application that draws with it, so it builds as a library
# of its own, in bend-gui-source/ of the project-gui repository. Two projects
# use it, each with that repository as a git submodule at project-gui/ and this
# directory added from project-gui/bend-gui-source/: Ghost Engine's editor and
# Ghost Todo. A change made here reaches either when its submodule is moved to
# the new commit.
#
# The application declares two targets before it adds this directory: `glad`
# (the GL loader, for its include directory) and `glfw`. How BendGUI is built
# against them is the application's choice:
#
#   BEND_GUI_HOSTED OFF (the default; Ghost Todo): a STATIC library that links
#     the application's own glad and GLFW.
#
#   BEND_GUI_HOSTED ON (Ghost Engine): an OBJECT library compiled into the one
#     image that draws with it and owns its frame state (the editor). Its GLFW
#     and its GL table are someone else's: the engine's runtime is GLFW's one
#     copy in the process and owns glad's table, and exports both. BendGUI then
#     takes their headers alone, links neither, and on Windows imports them
#     (GLAD_GLAPI_EXPORT, GLFW_DLL). Linking the glfw target there would put a
#     second GLFW into the editor, which knows nothing of the window the
#     runtime made.

option(BEND_GUI_HOSTED "Compile BendGUI into an image whose GLFW and glad are another's" OFF)

file(GLOB BEND_GUI_SOURCES CONFIGURE_DEPENDS "src/*.cpp")

# The native window hooks: the Cocoa file on macOS, its plain C++ twin elsewhere.
list(REMOVE_ITEM BEND_GUI_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/BendGUINative.cpp")
if(APPLE)
    list(APPEND BEND_GUI_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/BendGUIMacOS.mm")
else()
    list(APPEND BEND_GUI_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/BendGUINative.cpp")
endif()

if(BEND_GUI_HOSTED)
    add_library(bend-gui OBJECT ${BEND_GUI_SOURCES})
    # glad's header and glm are part of BendGUI.h, so they travel to whoever
    # uses this target; glad's directory only, because glad.c is the host's.
    # GLFW's directory only, for the same reason.
    target_include_directories(bend-gui
        PUBLIC src $<TARGET_PROPERTY:glad,INTERFACE_INCLUDE_DIRECTORIES>
        PRIVATE src/stb $<TARGET_PROPERTY:glfw,INTERFACE_INCLUDE_DIRECTORIES>
    )
    target_link_libraries(bend-gui PUBLIC glm)
else()
    add_library(bend-gui STATIC ${BEND_GUI_SOURCES})
    target_include_directories(bend-gui PUBLIC src PRIVATE src/stb)
    target_link_libraries(bend-gui PUBLIC glad glm glfw)
endif()

if(APPLE)
    target_link_libraries(bend-gui PRIVATE "-framework Cocoa")
endif()

if(WIN32)
    target_compile_definitions(bend-gui PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
    if(BEND_GUI_HOSTED)
        # The import side of glad's and GLFW's own switches: the host's DLL
        # exports them. Windows definitions the host makes PUBLIC do not reach
        # this target's compilation, so they are made here.
        target_compile_definitions(bend-gui PRIVATE GLAD_GLAPI_EXPORT GLFW_DLL)
    endif()
    # The dark caption, the window's own title bar and its glyphs, and the
    # system's app mode read from the registry (BendGUINative.cpp).
    target_link_libraries(bend-gui PRIVATE dwmapi user32 gdi32 advapi32)
endif()

# Where the fonts live. The application copies or embeds them, and this way it
# does not have to know the layout of this module.
set(BEND_GUI_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets" PARENT_SCOPE)

# Where the vendored stb headers live: an application may compile its own
# static stb_truetype and stb_image from them (Ghost Engine's runtime does), so
# they stay one copy.
set(BEND_GUI_STB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/stb" PARENT_SCOPE)

# The same path, reachable from anywhere that can see the target: a project
# that added the application is two scopes away, and PARENT_SCOPE reaches one.
set_target_properties(bend-gui PROPERTIES BEND_GUI_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")
