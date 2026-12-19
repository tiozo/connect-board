# Android only installs an update with a higher number. GitLab counts it up for every build.
set(CB_VERSION_CODE 3 CACHE STRING "Android version number")

find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2 Network Concurrent)
if(ANDROID)
    # Android has no OpenSSL of its own, so the app carries these.
    set(CB_ANDROID_OPENSSL "" CACHE PATH "Folder with OpenSSL built for Android")
    set(openssl_libraries "${CB_ANDROID_OPENSSL}/${ANDROID_ABI}")
    set(OPENSSL_INCLUDE_DIR "${CB_ANDROID_OPENSSL}/include" CACHE PATH "")
    set(OPENSSL_CRYPTO_LIBRARY "${openssl_libraries}/libcrypto_3.so" CACHE FILEPATH "")
    set(OPENSSL_SSL_LIBRARY "${openssl_libraries}/libssl_3.so" CACHE FILEPATH "")
endif()
find_package(OpenSSL REQUIRED)
qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(connectboard src/main.cpp src/ApiClient.cpp src/ApiClient.h src/DeviceKey.cpp src/DeviceKey.h src/InviteLink.cpp src/InviteLink.h third_party/qrcodegen/qrcodegen.cpp src/BoardModel.cpp src/BoardModel.h src/PostListModel.h)
target_link_libraries(connectboard PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Concurrent OpenSSL::Crypto)
qt_add_qml_module(connectboard
    URI ConnectBoard
    QML_FILES
        qml/Board.qml qml/PostGrid.qml qml/Viewer.qml
        qml/Account.qml qml/Friends.qml qml/Compose.qml
        qml/AppButton.qml qml/AppField.qml qml/ConfirmDialog.qml qml/NavBar.qml
)

set(CB_DEFAULT_SERVER "" CACHE STRING "Server address filled in on the join screen")
target_compile_definitions(connectboard PRIVATE CB_DEFAULT_SERVER="${CB_DEFAULT_SERVER}")

if(ANDROID)
    set_target_properties(connectboard PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android/package"
        # From 35 on, Android draws the app under the status bar, which the screens do not handle yet.
        QT_ANDROID_TARGET_SDK_VERSION 34
        QT_ANDROID_VERSION_CODE "${CB_VERSION_CODE}"
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_EXTRA_LIBS "${OPENSSL_CRYPTO_LIBRARY};${OPENSSL_SSL_LIBRARY}")
endif()

if(BUILD_TESTING AND NOT ANDROID)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    target_sources(connectboard PRIVATE ../tests/mobile/smoke.cpp ../tests/demo/ui_capture.cpp)
    target_include_directories(connectboard PRIVATE src)
    target_link_libraries(connectboard PRIVATE Qt6::Test)
    target_compile_definitions(connectboard PRIVATE BOARD_SMOKE_TEST)
    add_test(NAME mobile-shell COMMAND connectboard --smoke)
    set_tests_properties(mobile-shell PROPERTIES TIMEOUT 60)

    add_executable(connectboard_board_flow
        ../tests/mobile/board_flow.cpp
        src/ApiClient.cpp
        src/ApiClient.h
        src/DeviceKey.cpp
        src/DeviceKey.h
        src/InviteLink.cpp
        src/InviteLink.h
        third_party/qrcodegen/qrcodegen.cpp
        src/BoardModel.cpp
        src/BoardModel.h
        src/PostListModel.h
    )
    target_include_directories(connectboard_board_flow PRIVATE src)
    target_link_libraries(connectboard_board_flow PRIVATE Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Test OpenSSL::Crypto)
    add_test(NAME mobile-board-flow COMMAND connectboard_board_flow)
    set_tests_properties(mobile-board-flow PROPERTIES TIMEOUT 30)

    # Needs a running server, so tests/e2e/run.sh starts it instead of ctest.
    add_executable(connectboard_e2e
        ../tests/e2e/two_accounts.cpp
        src/ApiClient.cpp
        src/ApiClient.h
        src/DeviceKey.cpp
        src/DeviceKey.h
        src/InviteLink.cpp
        src/InviteLink.h
        third_party/qrcodegen/qrcodegen.cpp
        src/BoardModel.cpp
        src/BoardModel.h
        src/PostListModel.h
    )
    target_include_directories(connectboard_e2e PRIVATE src)
    target_link_libraries(connectboard_e2e PRIVATE Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Test OpenSSL::Crypto)
endif()
