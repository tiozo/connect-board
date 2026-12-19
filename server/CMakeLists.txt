set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui HttpServer Network Concurrent)
find_package(PostgreSQL REQUIRED)
find_package(OpenSSL REQUIRED)

add_library(connectboard_server_lib STATIC
    src/account.cpp
    src/account.h
    src/api.cpp
    src/api.h
    src/api_result.h
    src/cleanup.cpp
    src/cleanup.h
    src/cursor.cpp
    src/cursor.h
    src/database.cpp
    src/database.h
    src/health.cpp
    src/health.h
    src/login.cpp
    src/login.h
    src/login_methods.cpp
    src/login_methods.h
    src/media.cpp
    src/media.h
    src/media_processors.cpp
    src/media_processors.h
    src/multipart.cpp
    src/multipart.h
    src/posts.cpp
    src/posts.h
    src/request_limits.cpp
    src/request_limits.h
    src/retention.h
    src/relationships.cpp
    src/relationships.h
    src/welcome_page.cpp
    src/welcome_page.h
)
target_include_directories(connectboard_server_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(connectboard_server_lib PUBLIC cxx_std_20)
target_link_libraries(connectboard_server_lib PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::HttpServer
    Qt6::Network
    Qt6::Concurrent
    PostgreSQL::PostgreSQL
    OpenSSL::Crypto
)

add_executable(connectboard_server src/main.cpp)
set_target_properties(connectboard_server PROPERTIES OUTPUT_NAME connectboard-server)
target_link_libraries(connectboard_server PRIVATE connectboard_server_lib)

add_executable(connectboard_cleanup src/cleanup_main.cpp)
set_target_properties(connectboard_cleanup PROPERTIES OUTPUT_NAME connectboard-cleanup)
target_link_libraries(connectboard_cleanup PRIVATE connectboard_server_lib)

add_executable(connectboard_invite src/invite_main.cpp)
set_target_properties(connectboard_invite PROPERTIES OUTPUT_NAME connectboard-invite)
target_link_libraries(connectboard_invite PRIVATE connectboard_server_lib)

add_executable(connectboard_migrate src/migrate_main.cpp)
set_target_properties(connectboard_migrate PROPERTIES OUTPUT_NAME connectboard-migrate)
target_link_libraries(connectboard_migrate PRIVATE connectboard_server_lib)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(connectboard_server_tests
        ${CMAKE_SOURCE_DIR}/tests/integration/server/identity_relationship_tests.cpp
    )
    target_link_libraries(connectboard_server_tests PRIVATE connectboard_server_lib Qt6::Test)
    add_test(NAME server-identity-relationships COMMAND connectboard_server_tests)
    set_tests_properties(server-identity-relationships PROPERTIES TIMEOUT 120)
endif()
