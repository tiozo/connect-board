find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2 Network Concurrent)
qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(connectboard src/main.cpp src/ApiClient.cpp src/ApiClient.h src/BoardModel.cpp src/BoardModel.h src/PostListModel.h)
target_link_libraries(connectboard PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Concurrent)
qt_add_qml_module(connectboard
    URI ConnectBoard
    QML_FILES
        qml/Board.qml qml/PostGrid.qml qml/Viewer.qml
        qml/Account.qml qml/Friends.qml qml/Compose.qml
        qml/AppButton.qml qml/AppField.qml qml/ConfirmDialog.qml qml/NavBar.qml
)

# Lets dev/run.sh sign in through environment variables. Never enable in a release build.
option(CB_DEV_LOGIN "Read a local development access token from the environment" OFF)
if(CB_DEV_LOGIN)
    target_compile_definitions(connectboard PRIVATE CB_DEV_LOGIN)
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
        src/BoardModel.cpp
        src/BoardModel.h
        src/PostListModel.h
    )
    target_include_directories(connectboard_board_flow PRIVATE src)
    target_link_libraries(connectboard_board_flow PRIVATE Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Test)
    add_test(NAME mobile-board-flow COMMAND connectboard_board_flow)
    set_tests_properties(mobile-board-flow PROPERTIES TIMEOUT 30)

    # Needs a running server, so tests/e2e/run.sh starts it instead of ctest.
    add_executable(connectboard_e2e
        ../tests/e2e/two_accounts.cpp
        src/ApiClient.cpp
        src/ApiClient.h
        src/BoardModel.cpp
        src/BoardModel.h
        src/PostListModel.h
    )
    target_include_directories(connectboard_e2e PRIVATE src)
    target_link_libraries(connectboard_e2e PRIVATE Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Test)
endif()
