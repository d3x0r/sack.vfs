cmake_minimum_required(VERSION 3.21)
# limited by ubuntu 18 to 3.10
#cmake_minimum_required(VERSION 3.10)

set_property(GLOBAL PROPERTY USE_FOLDERS On)

# Compile parallelism is set per target, on sack_gui in CMakeLists.gui.txt, and
# deliberately NOT globally here.
#
# CMAKE_VS_GLOBALS applies to every generated project, and all but one of them
# -- sack, intershell, dekware, Dawn_External, OpenXR_External -- are
# ExternalProject wrappers that compile nothing. They are a single CustomBuild
# step that shells out to another msbuild. Routing those through MSBuild's
# MultiToolTask scheduler made Dawn_External report "exited with code -1"
# immediately after printing "Completed 'Dawn_External'": the sub-build had
# succeeded and installed, and the wrapper task still failed, which then took
# sack_gui's link with it.
#
# The sub-builds get their parallelism from their own CMAKE_ARGS instead, where
# it applies to the real compiling projects inside them.
project( UnusedProjectName )

ADD_DEFINITIONS( -DNODE_GYP_MODULE_NAME=sack_vfs )

if( MAKE_GUI )
include( CMakeLists.gui.txt )
else()
include( CMakeLists.vfs.txt )
endif( MAKE_GUI )

ADD_DEFINITIONS( -DV8_VERSION=${V8_VERSION})
ADD_DEFINITIONS( -DV8_MAJOR=${V8_MAJOR})
ADD_DEFINITIONS( -DV8_MINOR=${V8_MINOR})
ADD_DEFINITIONS( -DV8_PATCH=${V8_PATCH})
ADD_DEFINITIONS( -DV8_BUILD=${V8_BUILD})
