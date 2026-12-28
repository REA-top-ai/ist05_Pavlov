cmake_minimum_required(VERSION 3.28)
project(knights_bot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# compile_commands.json для подсказок редактора (VS Code: .vscode/c_cpp_properties.json)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Официальный SDK KnightFight (скачан с https://knights-fight.ru/sdk/kf-sdk.zip).
# Тесты SDK не собираем - SDK здесь зависимость (так советует docs/getting-started.md).
set(KF_SDK_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(kf-sdk/source ${CMAKE_CURRENT_BINARY_DIR}/kf_sdk_build)

# Логика бота: модель правил и стратегия (без сети - удобно тестировать).
add_library(bot_core STATIC
    src/Game.cpp
    src/Strategy.cpp
    src/Convert.cpp
    src/CancellableStream.cpp src/TimeoutHttpClient.cpp src/TopPolicy.cpp
)
target_include_directories(bot_core PUBLIC src)
# cpr (HTTP-библиотека SDK) нужна для своего потока событий; kf_sdk - раньше cpr,
# как советует docs/getting-started.md.
target_link_libraries(bot_core PUBLIC kf_sdk cpr::cpr)

# Сам бот: вход, лобби, матч, команды по UDP.
add_executable(knights_bot src/main.cpp)
target_link_libraries(knights_bot PRIVATE bot_core kf_sdk)

# Проверка модели правил на записанных матчах сервера.
add_executable(sim_check tools/sim_check.cpp)
target_link_libraries(sim_check PRIVATE bot_core)

# Офлайн-арена: наш бот против простых ботов в симуляторе.
add_executable(arena tools/arena.cpp)
target_link_libraries(arena PRIVATE bot_core)
