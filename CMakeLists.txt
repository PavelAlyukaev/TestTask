cmake_minimum_required(VERSION 3.21)
project(FileDatabase VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(SQLite3 REQUIRED)

if(TARGET SQLite3::SQLite3)
    set(FILE_DATABASE_SQLITE_TARGET SQLite3::SQLite3)
elseif(TARGET SQLite::SQLite3)
    set(FILE_DATABASE_SQLITE_TARGET SQLite::SQLite3)
else()
    add_library(FileDatabaseSQLite INTERFACE)
    target_include_directories(FileDatabaseSQLite INTERFACE
        ${SQLite3_INCLUDE_DIRS}
        ${SQLite3_INCLUDE_DIR}
    )
    target_link_libraries(FileDatabaseSQLite INTERFACE
        ${SQLite3_LIBRARIES}
        ${SQLite3_LIBRARY}
    )
    set(FILE_DATABASE_SQLITE_TARGET FileDatabaseSQLite)
endif()

qt_add_executable(FileDatabase
    src/main.cpp
    src/mainwindow.cpp
    src/mainwindow.h
    src/scanner.cpp
    src/scanner.h
    src/comparison.cpp
    src/comparison.h
    src/snapshotrepository.cpp
    src/snapshotrepository.h
    resources.qrc
)

target_link_libraries(FileDatabase PRIVATE Qt6::Widgets ${FILE_DATABASE_SQLITE_TARGET})

if(MSVC)
    target_compile_options(FileDatabase PRIVATE /utf-8)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(FileDatabase PRIVATE -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

if(WIN32)
    find_file(SQLITE3_RUNTIME_LIBRARY
        NAMES libsqlite3-0.dll sqlite3.dll
        PATHS "${CMAKE_PREFIX_PATH}/bin"
        REQUIRED
    )
    add_custom_command(TARGET FileDatabase POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SQLITE3_RUNTIME_LIBRARY}"
            "$<TARGET_FILE_DIR:FileDatabase>"
    )
endif()

install(TARGETS FileDatabase RUNTIME DESTINATION .)
