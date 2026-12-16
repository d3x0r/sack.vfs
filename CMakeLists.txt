cmake_minimum_required(VERSION 3.21)
# limited by ubuntu 18 to 3.10
#cmake_minimum_required(VERSION 3.10)

set_property(GLOBAL PROPERTY USE_FOLDERS On)

# Compile several files of a project at once under the Visual Studio generator.
#
# /MP is set in CMakeLists.gui.txt, but /MP is cl.exe's flag and this builds
# with the ClangCL toolset, where it does nothing. MSBuild's MultiToolTask is
# the equivalent: it batches a project's compile tasks and runs them in
# parallel, and it works for both toolsets.
#
# EnforceProcessCountAcrossBuilds keeps nested msbuild invocations -- the Dawn
# and OpenXR sub-builds are msbuild run from inside msbuild -- from each sizing
# a pool against the whole machine and oversubscribing it.
#
# Must be set before any target is created, hence up here. Ignored by every
# non-VS generator, so the Ninja builds on Linux are unaffected.
set( CMAKE_VS_GLOBALS
	"UseMultiToolTask=true"
	"EnforceProcessCountAcrossBuilds=true" )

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
