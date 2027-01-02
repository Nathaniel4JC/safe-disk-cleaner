cmake_minimum_required(VERSION 3.16)
# The version lives only in src/version.cpp.
file(STRINGS src/version.cpp version REGEX "kVersion = ")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" version "${version}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/version.cpp)
project(safe-disk-cleaner VERSION ${version} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

include(GNUInstallDirs)
include(CTest)
find_package(CutefishToolkit REQUIRED)
find_package(Threads REQUIRED)

# Core: model, safety rules, scanners, cleaner and the helper's operations.
# Nothing here depends on the user interface.
add_library(safe-disk-cleaner-core STATIC
    src/core/cache_info.cpp
    src/core/cleaner.cpp
    src/core/helper_ops.cpp
    src/core/model.cpp
    src/core/policy.cpp
    src/core/report.cpp
    src/core/scanners.cpp
    src/core/util.cpp
    src/version.cpp
)
target_include_directories(safe-disk-cleaner-core PUBLIC src)
target_link_libraries(safe-disk-cleaner-core PUBLIC Cutefish::ToolkitBase Threads::Threads)
target_compile_options(safe-disk-cleaner-core PRIVATE -Wall -Wextra)
# helperProgram() lives in the core library, so the installed helper path
# belongs here too (not only on the executable).
target_compile_definitions(safe-disk-cleaner-core PRIVATE
    SDC_HELPER_PATH="${CMAKE_INSTALL_FULL_LIBEXECDIR}/safe-disk-cleaner-helper")

# The privileged helper, installed where the polkit policy expects it.
add_executable(safe-disk-cleaner-helper src/helper/main.cpp)
target_link_libraries(safe-disk-cleaner-helper PRIVATE safe-disk-cleaner-core)
target_compile_options(safe-disk-cleaner-helper PRIVATE -Wall -Wextra)

# The application, in the Cutefish Toolkit.
add_library(safe-disk-cleaner-ui STATIC
    src/views/glyphs.cpp
    src/views/mainwindow.cpp
    src/views/widgets.cpp
)
target_link_libraries(safe-disk-cleaner-ui PUBLIC safe-disk-cleaner-core Cutefish::Toolkit)
target_compile_options(safe-disk-cleaner-ui PRIVATE -Wall -Wextra)
target_compile_definitions(safe-disk-cleaner-ui PRIVATE
    SDC_ICON_INSTALLED="${CMAKE_INSTALL_FULL_DATADIR}/icons/hicolor/scalable/apps/io.github.cyb3rl00m.SafeDiskCleaner.svg"
    SDC_ICON_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/data/icons/hicolor/scalable/apps/io.github.cyb3rl00m.SafeDiskCleaner.svg")

add_executable(safe-disk-cleaner src/main.cpp)
target_link_libraries(safe-disk-cleaner PRIVATE safe-disk-cleaner-ui)
target_compile_options(safe-disk-cleaner PRIVATE -Wall -Wextra)

install(TARGETS safe-disk-cleaner RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS safe-disk-cleaner-helper RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
install(FILES
    data/icons/hicolor/scalable/apps/io.github.cyb3rl00m.SafeDiskCleaner.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES
    data/icons/hicolor/256x256/apps/io.github.cyb3rl00m.SafeDiskCleaner.png
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
install(FILES data/io.github.cyb3rl00m.SafeDiskCleaner.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/io.github.cyb3rl00m.SafeDiskCleaner.metainfo.xml
    DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/io.github.cyb3rl00m.SafeDiskCleaner.policy
    DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)

if(BUILD_TESTING)
    add_test(NAME version COMMAND safe-disk-cleaner --version)
    set_tests_properties(version PROPERTIES PASS_REGULAR_EXPRESSION "Safe Disk Cleaner ${version}")

    add_executable(safe-disk-cleaner-coretest tests/coretest.cpp)
    target_link_libraries(safe-disk-cleaner-coretest PRIVATE safe-disk-cleaner-core)
    target_compile_options(safe-disk-cleaner-coretest PRIVATE -Wall -Wextra)
    add_test(NAME core COMMAND safe-disk-cleaner-coretest)

    add_executable(safe-disk-cleaner-uitest tests/uitest.cpp)
    target_link_libraries(safe-disk-cleaner-uitest PRIVATE safe-disk-cleaner-ui)
    target_compile_options(safe-disk-cleaner-uitest PRIVATE -Wall -Wextra)
    add_test(NAME ui COMMAND safe-disk-cleaner-uitest ${CMAKE_CURRENT_BINARY_DIR}/capturas)
endif()
