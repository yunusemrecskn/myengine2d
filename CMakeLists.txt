cmake_minimum_required(VERSION 3.20)

# Windows: bağımlılıklar (SDL2, GLEW, GLM, Box2D) vcpkg.json'dan kurulur. Araç
# zinciri verilmediyse bilinen yerlerde aranır; MyEngine.bat ilk çalıştırmada
# sabit sürümlü vcpkg'yi %LOCALAPPDATA%\MyEngine\vcpkg altına kurar.
# (project() çağrısından ÖNCE olmalı.)
if(CMAKE_HOST_WIN32 AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    foreach(_myengine_vcpkg_root IN ITEMS
            "$ENV{MYENGINE_VCPKG_ROOT}" "$ENV{LOCALAPPDATA}/MyEngine/vcpkg" "$ENV{VCPKG_ROOT}")
        if(_myengine_vcpkg_root AND
           EXISTS "${_myengine_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
            file(TO_CMAKE_PATH "${_myengine_vcpkg_root}/scripts/buildsystems/vcpkg.cmake"
                 _myengine_vcpkg_toolchain)
            set(CMAKE_TOOLCHAIN_FILE "${_myengine_vcpkg_toolchain}" CACHE FILEPATH
                "vcpkg araç zinciri")
            break()
        endif()
    endforeach()
endif()

project(MyEngine2D VERSION 5.1.0 LANGUAGES CXX C)

if(MSVC)
    # Kaynaklar UTF-8'dir: /utf-8 olmadan Türkçe arayüz metinleri (ş, ğ, İ...)
    # sistemin kod sayfasıyla okunur ve bozulur.
    add_compile_options(/utf-8)
    # Büyük test ve editör dosyaları (çok şablon örneği) COFF'un 65 bin bölüm
    # sınırını aşar (C1128).
    add_compile_options(/bigobj)
    # /MP: Visual Studio üretecinde proje içinde paralel derleme. Ninja zaten
    # dosya başına paralel derler; derleme önbelleği (sccache, CI) /MP'yi kaldırmaz.
    if(CMAKE_GENERATOR MATCHES "Visual Studio")
        add_compile_options(/MP)
    endif()
    # getenv/sprintf "güvensiz" uyarıları (C4996): standart C işlevleri bilerek
    # kullanılır; _s sürümleri taşınabilir değildir.
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    # Sistem/Homebrew bağımlılıkları genellikle makinenin güncel macOS
    # sürümü için derlenir. Eski bir hedefi zorlamak yanıltıcı bir bundle ve
    # linker uyarıları üretir. Dağıtım CI'ı isterse bunu açıkça override eder.
    execute_process(
        COMMAND /usr/bin/sw_vers -productVersion
        OUTPUT_VARIABLE MYENGINE_HOST_MACOS_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    string(REGEX MATCH "^[0-9]+\\.[0-9]+"
           MYENGINE_HOST_MACOS_TARGET "${MYENGINE_HOST_MACOS_VERSION}")
    if(MYENGINE_HOST_MACOS_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "${MYENGINE_HOST_MACOS_TARGET}"
            CACHE STRING "Minimum supported macOS version")
    endif()
endif()

option(MYENGINE_BUILD_EDITOR "Build the editor-enabled executable" ON)
option(MYENGINE_ENABLE_OPENGL "Build the OpenGL render backend" ON)
option(MYENGINE_ENABLE_METAL  "Build the Metal render backend (macOS only)" ${APPLE})
option(MYENGINE_ENABLE_VULKAN "Build the Vulkan render backend" ON)

if(MYENGINE_ENABLE_METAL AND NOT APPLE)
    message(WARNING "Metal backend yalnizca macOS'ta derlenebilir; kapatiliyor.")
    set(MYENGINE_ENABLE_METAL OFF CACHE BOOL "" FORCE)
endif()
if(APPLE)
    enable_language(OBJCXX)
endif()
option(MYENGINE_ENABLE_WARNINGS "Enable useful compiler warnings" ON)
option(MYENGINE_ENABLE_SANITIZERS "Enable Address/UndefinedBehavior sanitizers" OFF)
option(MYENGINE_BUILD_BENCH "Build the MyEngineRenderBench measurement tool" ON)

include(CTest)
include(CheckIPOSupported)

# ---- Dependencies -----------------------------------------------------------
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND)
    find_package(SDL2 REQUIRED)
endif()

# Render API dependencies are discovered only when their backend is requested.
# Vulkan is an optional enhancement in the default configuration: machines
# without an SDK can still build with OpenGL/Metal instead of failing configure.
if(MYENGINE_ENABLE_OPENGL)
    find_package(GLEW REQUIRED)
    find_package(OpenGL REQUIRED)
endif()

if(MYENGINE_ENABLE_VULKAN)
    find_package(Vulkan QUIET)
    if(NOT Vulkan_FOUND OR NOT TARGET Vulkan::Vulkan)
        message(WARNING
            "Vulkan SDK bulunamadi; Vulkan backend kapatiliyor. "
            "OpenGL veya Metal ile devam edilecek.")
        set(MYENGINE_ENABLE_VULKAN OFF CACHE BOOL
            "Build the Vulkan render backend" FORCE)
    endif()
endif()

if(NOT MYENGINE_ENABLE_OPENGL AND
   NOT MYENGINE_ENABLE_METAL AND
   NOT MYENGINE_ENABLE_VULKAN)
    message(FATAL_ERROR
        "En az bir render backend etkin olmali: OpenGL, Metal veya Vulkan.")
endif()

# Box2D v3 can come from Homebrew/vcpkg/a system prefix. A custom install root
# remains supported for CI and source-built Box2D installations.
set(BOX2D_ROOT "" CACHE PATH "Box2D v3 installation prefix")
if(BOX2D_ROOT)
    list(PREPEND CMAKE_PREFIX_PATH "${BOX2D_ROOT}")
endif()
find_package(box2d CONFIG REQUIRED)
# GLM yalnız başlık dosyalarıdır; hedefi varsa (vcpkg, Homebrew) bağlanır.
find_package(glm CONFIG QUIET)

# ---- Kullanıcı shader'ları (.shader) ------------------------------------------
# Godot benzeri shader dili: kullanıcı kodu GLSL 450 şablonuna sarılır,
# glslang ile SPIR-V'ye derlenir (Vulkan), SPIRV-Cross ile GLSL 330 (OpenGL) ve
# MSL'e (Metal) çevrilir. Böylece üç backend aynı derlenmiş kodu çalıştırır.
# Derleyici bulunamazsa özellik kapanır: materyalli çizimler varsayılan
# shader'la yapılır, motor yine derlenir.
option(MYENGINE_ENABLE_SHADER_COMPILER "Kullanıcı shader'larını (.shader) derle" ON)
set(MYENGINE_SHADER_COMPILER_LIBS)
if(MYENGINE_ENABLE_SHADER_COMPILER)
    find_package(glslang CONFIG QUIET)
    if(NOT TARGET glslang::glslang OR NOT TARGET glslang::SPIRV)
        message(WARNING "glslang bulunamadi; kullanici shader'lari kapatiliyor.")
        set(MYENGINE_ENABLE_SHADER_COMPILER OFF)
    endif()
endif()
if(MYENGINE_ENABLE_SHADER_COMPILER)
    find_package(spirv_cross_core CONFIG QUIET)
    find_package(spirv_cross_glsl CONFIG QUIET)
    if(APPLE)
        find_package(spirv_cross_msl CONFIG QUIET)
    endif()
    if(NOT TARGET spirv-cross-glsl OR (APPLE AND NOT TARGET spirv-cross-msl))
        # Sistemde yoksa sabit sürüm kaynaktan derlenir (yalnız gereken kısımlar).
        include(FetchContent)
        set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_STATIC ON CACHE BOOL "" FORCE)
        set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
        FetchContent_Declare(spirv_cross
            GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
            GIT_TAG        vulkan-sdk-1.4.350.1
            GIT_SHALLOW    TRUE)
        FetchContent_MakeAvailable(spirv_cross)
    endif()
    list(APPEND MYENGINE_SHADER_COMPILER_LIBS
        glslang::glslang glslang::SPIRV spirv-cross-core spirv-cross-glsl)
    if(TARGET glslang::glslang-default-resource-limits)
        list(APPEND MYENGINE_SHADER_COMPILER_LIBS glslang::glslang-default-resource-limits)
    endif()
    if(APPLE)
        list(APPEND MYENGINE_SHADER_COMPILER_LIBS spirv-cross-msl)
    endif()
endif()

# SDL2main bağlanmaz: bütün programlar (editör, testler, araçlar) kendi
# main()'ini tanımlar ve SDL_MAIN_HANDLED ile SDL'nin main'i SDL_main'e
# çevirmesi kapatılır (bkz. MyEngineRuntime tanımları). Windows'ta testlerdeki
# "int main()" aksi halde SDL_main imzasıyla çakışıp bağlanamıyordu.
set(MYENGINE_SDL_LIBS)
if(TARGET SDL2::SDL2)
    list(APPEND MYENGINE_SDL_LIBS SDL2::SDL2)
elseif(TARGET SDL2::SDL2-static)
    list(APPEND MYENGINE_SDL_LIBS SDL2::SDL2-static)
else()
    list(APPEND MYENGINE_SDL_LIBS ${SDL2_LIBRARIES})
endif()

# ---- Vendored Dear ImGui ----------------------------------------------------
add_library(myengine_imgui STATIC
    ThirdParty/imgui/imgui.cpp
    ThirdParty/imgui/imgui_draw.cpp
    ThirdParty/imgui/imgui_tables.cpp
    ThirdParty/imgui/imgui_widgets.cpp
    ThirdParty/imgui/imgui_demo.cpp
    ThirdParty/imgui/backends/imgui_impl_sdl2.cpp
)
if(MYENGINE_ENABLE_OPENGL)
    target_sources(myengine_imgui PRIVATE
        ThirdParty/imgui/backends/imgui_impl_opengl3.cpp)
endif()
if(MYENGINE_ENABLE_METAL)
    target_sources(myengine_imgui PRIVATE
        ThirdParty/imgui/backends/imgui_impl_metal.mm)
endif()
if(MYENGINE_ENABLE_VULKAN)
    target_sources(myengine_imgui PRIVATE
        ThirdParty/imgui/backends/imgui_impl_vulkan.cpp)
endif()
target_include_directories(myengine_imgui
    PUBLIC
        ThirdParty/imgui
        ThirdParty/imgui/backends
        ${SDL2_INCLUDE_DIRS}
)
target_link_libraries(myengine_imgui PUBLIC ${MYENGINE_SDL_LIBS})
if(MYENGINE_ENABLE_OPENGL)
    target_link_libraries(myengine_imgui PUBLIC OpenGL::GL)
endif()
if(MYENGINE_ENABLE_VULKAN)
    target_link_libraries(myengine_imgui PUBLIC Vulkan::Vulkan)
endif()

# ---- Engine library ---------------------------------------------------------
# Motor = Engine/ (katmanlar: docs/MIMARI.md, tools/check_layers.py). Include
# kökü Engine/'dır: "Core/Log.h", "Scene/Scene.h", <Engine.h>.
# Editör (Editor/) ayrı bir kütüphanedir (myengine_editor); oyuna girmez.
file(GLOB_RECURSE MYENGINE_ALL_CPP CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/Engine/*.cpp")
file(GLOB_RECURSE MYENGINE_EDITOR_CPP CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/Editor/*.cpp")
if(NOT MYENGINE_ENABLE_OPENGL)
    list(REMOVE_ITEM MYENGINE_ALL_CPP
        "${CMAKE_SOURCE_DIR}/Engine/RHI/GLDevice.cpp")
endif()
if(NOT MYENGINE_ENABLE_VULKAN)
    list(REMOVE_ITEM MYENGINE_ALL_CPP
        "${CMAKE_SOURCE_DIR}/Engine/RHI/VulkanDevice.cpp")
endif()

set(MYENGINE_BACKEND_SOURCES)
if(MYENGINE_ENABLE_METAL)
    list(APPEND MYENGINE_BACKEND_SOURCES Engine/RHI/MetalDevice.mm)
endif()

# Script host: projelerin C++ script'leri ayrı bir modüle derlenip çalışırken
# yüklenir (Editor/ScriptBuilder, Gameplay/ScriptModule).
#   macOS   : motor çalıştırılabilir dosyanın içinde, sembolleri dışa açık
#   Windows : motor MyEngineCore.dll; editör, oyun çalıştırıcısı ve script
#             DLL'leri onu kullanır (yeniden adlandırılan oyun .exe'si de)
# Diğer platformlarda örnek oyunun script'leri uygulamaya gömülür.
set(MYENGINE_SCRIPT_HOST OFF)
set(MYENGINE_CORE_SHARED OFF)
# macOS: 3.24 WHOLE_ARCHIVE bağlama, 3.27 editörün $<COMPILE_ONLY:...> bağı için.
if(APPLE AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.27)
    set(MYENGINE_SCRIPT_HOST ON)
elseif(WIN32 AND MSVC)
    set(MYENGINE_SCRIPT_HOST ON)
    set(MYENGINE_CORE_SHARED ON)
endif()

if(MYENGINE_CORE_SHARED)
    add_library(MyEngineRuntime SHARED ${MYENGINE_ALL_CPP} ${MYENGINE_BACKEND_SOURCES})
    # Fonksiyonlar otomatik dışa açılır; statik verisi olan sınıflar
    # MYENGINE_API ile işaretlidir (Core/Export.h).
    set_target_properties(MyEngineRuntime PROPERTIES
        OUTPUT_NAME MyEngineCore
        WINDOWS_EXPORT_ALL_SYMBOLS ON)
    target_compile_definitions(MyEngineRuntime
        PRIVATE MYENGINE_BUILDING_CORE
        PUBLIC  MYENGINE_CORE_DLL)
    # Dışa açık sınıflardaki STL üyeleri için (C4251/C4275) uyarılar.
    target_compile_options(MyEngineRuntime PUBLIC /wd4251 /wd4275)
    # Sanal tablosu olan MYENGINE_API sınıfları (Application) hem dllexport
    # hem otomatik .def ile dışa açılır; bağlayıcı aynı sembolün ikinci
    # kaydını yok sayar (LNK4197). İki yol da gerekli: dllexport satır içi
    # üyeleri de DLL'e koyar, .def geri kalan her şeyi.
    target_link_options(MyEngineRuntime PRIVATE /IGNORE:4197)
else()
    add_library(MyEngineRuntime STATIC ${MYENGINE_ALL_CPP} ${MYENGINE_BACKEND_SOURCES})
endif()

# Güncelleme denetimi: yayın sayfasının JSON adresi (GitHub releases/latest
# biçimi). Boşsa editör güncelleme denetlemez.
set(MYENGINE_UPDATE_URL "https://api.github.com/repos/MemoryHearth/MyEngine2D/releases/latest"
    CACHE STRING "Yeni sürüm denetimi için yayın JSON adresi (boş = kapalı)")
set_property(SOURCE Editor/Tools/UpdateChecker.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    MYENGINE_UPDATE_URL="${MYENGINE_UPDATE_URL}")

# Dağıtım derlemesi (paketlenmiş uygulama): motor verileri yalnız uygulamanın
# içinden okunur; geliştiricinin kaynak ağacına giden yol ikili dosyaya girmez.
option(MYENGINE_DIST "Dağıtım derlemesi (kaynak ağacı yolu gömülmez)" OFF)
if(NOT MYENGINE_DIST)
    set_property(SOURCE Engine/Platform/PlatformPaths.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        MYENGINE_DEV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()
target_include_directories(MyEngineRuntime
    PUBLIC
        ${CMAKE_SOURCE_DIR}/Engine
)
target_include_directories(MyEngineRuntime SYSTEM
    PUBLIC
        ${CMAKE_SOURCE_DIR}/ThirdParty
        ${SDL2_INCLUDE_DIRS}
)
target_link_libraries(MyEngineRuntime
    PUBLIC
        ${MYENGINE_SDL_LIBS}
        box2d::box2d
)
if(MYENGINE_SHADER_COMPILER_LIBS)
    # Derleyici yalnız motorun içinde kullanılır (Renderer/ShaderCompiler.cpp).
    target_link_libraries(MyEngineRuntime PRIVATE ${MYENGINE_SHADER_COMPILER_LIBS})
endif()
if(TARGET glm::glm)
    target_link_libraries(MyEngineRuntime PUBLIC glm::glm)
endif()
if(MYENGINE_ENABLE_OPENGL)
    target_link_libraries(MyEngineRuntime PUBLIC GLEW::GLEW OpenGL::GL)
endif()
if(MYENGINE_ENABLE_VULKAN)
    target_link_libraries(MyEngineRuntime PUBLIC Vulkan::Vulkan)
endif()
if(UNIX AND NOT APPLE)
    target_link_libraries(MyEngineRuntime PUBLIC dl pthread m)
endif()
if(APPLE)
    if(MYENGINE_ENABLE_OPENGL)
        target_compile_definitions(MyEngineRuntime PUBLIC GL_SILENCE_DEPRECATION)
    endif()
    target_link_libraries(MyEngineRuntime PUBLIC "-framework Cocoa")
elseif(WIN32)
    target_link_libraries(MyEngineRuntime PUBLIC ole32 shell32 ws2_32)   # ws2_32: LocalSocket (C2.8)
endif()

if(MYENGINE_ENABLE_METAL)
    # A single source drives both offline libraries and the runtime fallback.
    set(MYENGINE_METAL_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated/metal")
    file(MAKE_DIRECTORY "${MYENGINE_METAL_GENERATED}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/batch.metal"
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/cull.metal"
        "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/bloom.metal")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/batch.metal" MYENGINE_METAL_SOURCE)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/cull.metal" MYENGINE_METAL_CULL_SOURCE)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/bloom.metal" MYENGINE_METAL_BLOOM_SOURCE)
    configure_file(cmake/metal_shader_source.h.in
        "${MYENGINE_METAL_GENERATED}/metal_shader_source.h" @ONLY)
    target_include_directories(MyEngineRuntime PRIVATE "${MYENGINE_METAL_GENERATED}")
    find_program(MYENGINE_XCRUN xcrun)
    set(MYENGINE_METAL_XCRUN_OPTIONS)
    if(MYENGINE_XCRUN)
        # Recent Xcode installations can expose a launcher without the actual
        # downloadable Metal toolchain. Finding the launcher is insufficient.
        execute_process(COMMAND "${MYENGINE_XCRUN}" --sdk macosx metal --version
            RESULT_VARIABLE MYENGINE_METAL_COMPILER_RESULT
            OUTPUT_QUIET ERROR_QUIET)
        if(NOT MYENGINE_METAL_COMPILER_RESULT EQUAL 0)
            # The downloadable toolchain may be installed without replacing
            # Xcode's default launcher. Resolve its registered identifier.
            execute_process(COMMAND xcodebuild -showComponent MetalToolchain -json
                OUTPUT_VARIABLE MYENGINE_METAL_COMPONENT
                RESULT_VARIABLE MYENGINE_METAL_COMPONENT_RESULT ERROR_QUIET)
            if(MYENGINE_METAL_COMPONENT_RESULT EQUAL 0)
                string(JSON MYENGINE_METAL_TOOLCHAIN ERROR_VARIABLE MYENGINE_METAL_JSON_ERROR
                    GET "${MYENGINE_METAL_COMPONENT}" toolchainIdentifier)
                if(NOT MYENGINE_METAL_JSON_ERROR)
                    set(MYENGINE_METAL_XCRUN_OPTIONS --toolchain "${MYENGINE_METAL_TOOLCHAIN}")
                    execute_process(COMMAND "${MYENGINE_XCRUN}" ${MYENGINE_METAL_XCRUN_OPTIONS}
                        --sdk macosx metal --version RESULT_VARIABLE MYENGINE_METAL_COMPILER_RESULT
                        OUTPUT_QUIET ERROR_QUIET)
                endif()
            endif()
        endif()
    endif()
    if(MYENGINE_XCRUN AND MYENGINE_METAL_COMPILER_RESULT EQUAL 0)
        set(MYENGINE_METAL_LIBRARIES)
        foreach(VARIANT IN ITEMS batch ordinary indexed cull bloom)
            set(MYENGINE_METAL_DEFINES)
            if(VARIANT STREQUAL "ordinary")
                list(APPEND MYENGINE_METAL_DEFINES -DMYENGINE_ORDINARY_SPRITES=1)
            elseif(VARIANT STREQUAL "indexed")
                list(APPEND MYENGINE_METAL_DEFINES -DMYENGINE_INDEXED_TEXTURES=1)
            endif()
            set(MYENGINE_METAL_INPUT batch)
            if(VARIANT STREQUAL "cull" OR VARIANT STREQUAL "bloom")
                set(MYENGINE_METAL_INPUT "${VARIANT}")
            endif()
            add_custom_command(OUTPUT "${MYENGINE_METAL_GENERATED}/${VARIANT}.metallib"
                COMMAND "${MYENGINE_XCRUN}" ${MYENGINE_METAL_XCRUN_OPTIONS} --sdk macosx metal -std=macos-metal2.3
                    ${MYENGINE_METAL_DEFINES} -c
                    "${CMAKE_CURRENT_SOURCE_DIR}/Engine/RHI/shaders/${MYENGINE_METAL_INPUT}.metal"
                    -o "${MYENGINE_METAL_GENERATED}/${VARIANT}.air"
                COMMAND "${MYENGINE_XCRUN}" ${MYENGINE_METAL_XCRUN_OPTIONS} --sdk macosx metallib
                    "${MYENGINE_METAL_GENERATED}/${VARIANT}.air"
                    -o "${MYENGINE_METAL_GENERATED}/${VARIANT}.metallib"
                DEPENDS "Engine/RHI/shaders/${MYENGINE_METAL_INPUT}.metal" VERBATIM)
            list(APPEND MYENGINE_METAL_LIBRARIES "${MYENGINE_METAL_GENERATED}/${VARIANT}.metallib")
        endforeach()
        add_custom_command(OUTPUT "${MYENGINE_METAL_GENERATED}/metal_shader_library.h"
            COMMAND "${CMAKE_COMMAND}" "-DLIBRARY_DIR=${MYENGINE_METAL_GENERATED}"
                "-DOUTPUT=${MYENGINE_METAL_GENERATED}/metal_shader_library.h"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedMetal.cmake"
            DEPENDS ${MYENGINE_METAL_LIBRARIES} cmake/EmbedMetal.cmake VERBATIM)
        target_sources(MyEngineRuntime PRIVATE "${MYENGINE_METAL_GENERATED}/metal_shader_library.h")
        target_compile_definitions(MyEngineRuntime PRIVATE MYENGINE_METAL_OFFLINE=1)
    else()
        message(STATUS "Metal offline toolchain unavailable: using embedded canonical MSL")
    endif()
    # imgui'nin Metal arka ucu ve MetalDevice.mm ARC ile yazilmistir.
    # Yeni SDK başlıklarının eski deployment target'ları için ürettiği
    # binlerce sistem uyarısı motorun kendi uyarılarını görünmez kılmamalı.
    set(MYENGINE_OBJCXX_SYSTEM_WARNING_FLAGS
        -Wno-nullability-extension
        -Wno-variadic-macro-arguments-omitted
        -Wno-unguarded-availability-new
        -Wno-invalid-utf8
        -Wno-missing-method-return-type
        -Wno-unused-parameter
        -Wno-gnu-anonymous-struct
        -Wno-nested-anon-types
        -Wno-variadic-macros
        -Wno-deprecated-declarations
        -Wno-zero-length-array)
    set_source_files_properties(
        Engine/RHI/MetalDevice.mm
        Editor/ImGuiBackend/ImGuiBackendMetal.mm
        ThirdParty/imgui/backends/imgui_impl_metal.mm
        PROPERTIES COMPILE_OPTIONS
        "-fobjc-arc;${MYENGINE_OBJCXX_SYSTEM_WARNING_FLAGS}")
    target_link_libraries(MyEngineRuntime PUBLIC
        "-framework Metal"
        "-framework MetalKit"
        "-framework QuartzCore"
        "-framework Foundation"
        "-framework Cocoa")
    target_link_libraries(myengine_imgui PUBLIC
        "-framework Metal"
        "-framework QuartzCore")
endif()

if(APPLE)
    set_source_files_properties(Editor/Tools/NativeFileDialogMac.mm Editor/Shell/NativeMenuMac.mm
        PROPERTIES COMPILE_OPTIONS
        "-fobjc-arc;${MYENGINE_OBJCXX_SYSTEM_WARNING_FLAGS}")
    # miniaudio'nun CoreAudio sistem başlıkları C++ pedantic modunda yüzlerce
    # nullability uyarısı üretir; uygulama kodunun uyarıları açık kalır.
    set_source_files_properties(Audio/AudioEngine.cpp
        PROPERTIES COMPILE_OPTIONS
        "-Wno-nullability-extension;-Wno-variadic-macro-arguments-omitted")
endif()

# ---- Render backends --------------------------------------------------------
target_compile_definitions(MyEngineRuntime PUBLIC
    SDL_MAIN_HANDLED
    MYENGINE_HAS_OPENGL=$<IF:$<BOOL:${MYENGINE_ENABLE_OPENGL}>,1,0>
    MYENGINE_HAS_METAL=$<IF:$<BOOL:${MYENGINE_ENABLE_METAL}>,1,0>
    MYENGINE_HAS_VULKAN=$<IF:$<BOOL:${MYENGINE_ENABLE_VULKAN}>,1,0>
    MYENGINE_HAS_SHADER_COMPILER=$<IF:$<BOOL:${MYENGINE_ENABLE_SHADER_COMPILER}>,1,0>
)
# Sürüm yalnız motorun kendi kaynaklarında: script SDK'sının bayraklarına
# girerse her sürümde bütün script'ler gereksiz yere yeniden derlenirdi.
target_compile_definitions(MyEngineRuntime PRIVATE MYENGINE_VERSION="${PROJECT_VERSION}")

if(MYENGINE_ENABLE_WARNINGS)
    if(MSVC)
        target_compile_options(MyEngineRuntime PRIVATE /W4 /permissive-)
    else()
        target_compile_options(MyEngineRuntime PRIVATE
            -Wall -Wextra -Wpedantic
        )
    endif()
endif()

if(MYENGINE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(MyEngineRuntime PUBLIC
        -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(MyEngineRuntime PUBLIC -fsanitize=address,undefined)
endif()

check_ipo_supported(RESULT MYENGINE_IPO_SUPPORTED OUTPUT MYENGINE_IPO_ERROR)
# Windows'ta motor DLL'i IPO'suz: /GL nesneleri LTCG ara biçimindedir ve
# WINDOWS_EXPORT_ALL_SYMBOLS'un sembol tarayıcısı onları okuyamaz
# ("unrecognized file format"). Editör ve oyun çalıştırıcısı IPO ile derlenir.
if(MYENGINE_IPO_SUPPORTED AND NOT MYENGINE_CORE_SHARED)
    set_property(TARGET MyEngineRuntime PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
endif()

# ---- Editör kütüphanesi -----------------------------------------------------
# ImGui editörü, arayüz arka uçları, script derleyici ve dışa aktarıcı. Yalnız
# editöre ve testlere bağlanır; oyun çalıştırıcısı (MyEnginePlayer) ImGui'siz
# kalır. Windows'ta motoru MyEngineCore.dll'den kullanır.
add_library(myengine_editor STATIC ${MYENGINE_EDITOR_CPP})
if(APPLE)
    target_sources(myengine_editor PRIVATE Editor/Tools/NativeFileDialogMac.mm)
    target_sources(myengine_editor PRIVATE Editor/Shell/NativeMenuMac.mm)
endif()
if(MYENGINE_ENABLE_METAL)
    target_sources(myengine_editor PRIVATE Editor/ImGuiBackend/ImGuiBackendMetal.mm)
endif()
target_link_libraries(myengine_editor PUBLIC myengine_imgui)
# Editör başlıkları depo kökünden: "Editor/App/EditorApp.h".
target_include_directories(myengine_editor PUBLIC ${CMAKE_SOURCE_DIR})
if(APPLE AND MYENGINE_SCRIPT_HOST)
    # Çalıştırıcılar runtime'ı WHOLE_ARCHIVE ile bağlar ve CMake aynı
    # kütüphanenin bir de düz bağlanmasını reddeder: editör yalnız kullanım
    # gereksinimlerini alır, runtime'ı her son hedef kendi biçimiyle bağlar.
    target_link_libraries(myengine_editor PUBLIC "$<COMPILE_ONLY:MyEngineRuntime>")
else()
    target_link_libraries(myengine_editor PUBLIC MyEngineRuntime)
endif()
target_compile_definitions(myengine_editor PRIVATE MYENGINE_VERSION="${PROJECT_VERSION}")
if(MYENGINE_ENABLE_WARNINGS)
    if(MSVC)
        target_compile_options(myengine_editor PRIVATE /W4 /permissive-)
    else()
        target_compile_options(myengine_editor PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
if(MYENGINE_IPO_SUPPORTED)
    set_property(TARGET myengine_editor PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
endif()

# ---- Editor / runtime executable -------------------------------------------
# ---- Gömülü oyun (yalnız script host'suz derleme) ------------------------------
# Motor oyun tanımaz: kullanıcı projelerinin script'lerini editör derler
# (Editor/ScriptBuilder), oyun çalışırken yükler. Script host'u olmayan
# platformlarda (macOS/Windows dışı) script'ler uygulamaya gömülmek zorundadır;
# hangi oyunun gömüleceği bir yapılandırma seçeneğidir.
# Scripts/ altındaki .cpp'ler bilerek statik kütüphaneye DEĞİL doğrudan
# çalıştırılabilir hedefe eklenir: MYENGINE_REGISTER_SCRIPT yalnız bir global
# nesne yarattığından, statik kütüphanede kalsalardı bağlayıcı "kimse
# kullanmıyor" deyip obje dosyasını atar ve script hiç kaydolmazdı.
set(MYENGINE_EMBEDDED_GAME_DIR "${CMAKE_SOURCE_DIR}/templates/sonfener" CACHE PATH
    "Script host'suz derlemede uygulamaya gömülen oyunun proje klasörü")
file(GLOB MYENGINE_EMBEDDED_GAME_SCRIPTS CONFIGURE_DEPENDS "${MYENGINE_EMBEDDED_GAME_DIR}/Scripts/*.cpp")

# ---- Script'ler: projeye özel modül (C++ hot reload) -------------------------
if(MYENGINE_SCRIPT_HOST)
    message(STATUS "Script'ler: proje modülü (script host)")
    target_compile_definitions(MyEngineRuntime PUBLIC MYENGINE_SCRIPT_HOST=1)

    # Windows: Türkçe karakterli yollar için UTF-8 kod sayfası (manifest).
    set(MYENGINE_HOST_EXTRA_SOURCES)
    if(WIN32)
        configure_file(cmake/app.rc.in "${CMAKE_BINARY_DIR}/app.rc" @ONLY)
        list(APPEND MYENGINE_HOST_EXTRA_SOURCES
            "${CMAKE_SOURCE_DIR}/cmake/windows.manifest"
            "${CMAKE_BINARY_DIR}/app.rc")
    elseif(APPLE)
        list(APPEND MYENGINE_HOST_EXTRA_SOURCES "${CMAKE_SOURCE_DIR}/cmake/AppIcon.icns")
    endif()

    # Giriş noktaları (B10d): editör ve oyun çalıştırıcısı; ortak oyun yolu Runtime/GameLauncher.
    if(MYENGINE_BUILD_EDITOR)
        add_executable(MyEngine Apps/Editor/main.cpp ${MYENGINE_HOST_EXTRA_SOURCES})
    else()
        add_executable(MyEngine Apps/Player/main.cpp ${MYENGINE_HOST_EXTRA_SOURCES})
    endif()
    add_executable(MyEnginePlayer Apps/Player/main.cpp ${MYENGINE_HOST_EXTRA_SOURCES})

    if(APPLE)
        # Script'ler Box2D ve SDL fonksiyonlarını doğrudan çağırabilir. Bu
        # kütüphaneler statikse (dağıtım derlemesi) motorun kullanmadığı
        # fonksiyonları da uygulamada kalmalı; paylaşımlıysa (Homebrew) zaten var.
        set(MYENGINE_SCRIPT_HOST_FORCE_LOAD)
        foreach(_lib IN ITEMS box2d::box2d SDL2::SDL2-static SDL2::SDL2)
            if(TARGET ${_lib})
                get_target_property(_type ${_lib} TYPE)
                if(_type STREQUAL "STATIC_LIBRARY")
                    list(APPEND MYENGINE_SCRIPT_HOST_FORCE_LOAD "LINKER:-force_load,$<TARGET_FILE:${_lib}>")
                endif()
            endif()
        endforeach()
        foreach(_host IN ITEMS MyEngine MyEnginePlayer)
            # WHOLE_ARCHIVE: kullanılmayan motor nesneleri de girer (script'ler
            # çağırabilir). export_dynamic: IPO/LTO dışa açık sembolleri silmesin.
            target_link_libraries(${_host} PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,MyEngineRuntime>")
            set_target_properties(${_host} PROPERTIES ENABLE_EXPORTS ON)
            target_link_options(${_host} PRIVATE "LINKER:-export_dynamic" ${MYENGINE_SCRIPT_HOST_FORCE_LOAD})
        endforeach()
        set_target_properties(MyEnginePlayer PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "MyEngine Player"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.myengine.player"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/cmake/Info.plist.in"
            BUILD_RPATH "/opt/homebrew/lib"
            INSTALL_RPATH "@executable_path/../Frameworks")
        set(_player_location "$<TARGET_BUNDLE_DIR:MyEnginePlayer>")
    else()
        target_link_libraries(MyEngine PRIVATE MyEngineRuntime)
        target_link_libraries(MyEnginePlayer PRIVATE MyEngineRuntime)
        if(MSVC)
            # Oyun çalıştırıcısı her yapılandırmada penceresiz açılır (oynayan
            # kişi konsol görmez); günlük dosyaya yazılır.
            target_link_options(MyEnginePlayer PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
        endif()
        set(_player_location "$<TARGET_FILE:MyEnginePlayer>")
    endif()
    if(MYENGINE_IPO_SUPPORTED)
        set_property(TARGET MyEnginePlayer PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
    if(NOT MYENGINE_DIST)
        set_property(SOURCE Editor/Tools/GameExporter.cpp APPEND PROPERTY COMPILE_DEFINITIONS
            MYENGINE_DEV_PLAYER="${_player_location}")
    endif()
    add_dependencies(MyEngine MyEnginePlayer)

    # Script SDK tanımı (geliştirme): başlık klasörleri, tanımlar ve bayraklar
    # motorun kendi derlemesinden alınır. Paketlenmiş uygulama aynı biçimde
    # <motor verisi>/sdk/script_sdk.txt taşır (tools/make_script_sdk.py).
    # Çok yapılandırmalı üreticilerde (Visual Studio) her yapılandırmaya ayrı dosya.
    string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" _myengine_src_regex "${CMAKE_SOURCE_DIR}/Engine")
    set(_sdk_inc "$<TARGET_PROPERTY:MyEngineRuntime,INTERFACE_INCLUDE_DIRECTORIES>")
    set(_sdk_sys "$<REMOVE_DUPLICATES:$<FILTER:${_sdk_inc},EXCLUDE,^${_myengine_src_regex}$>>")
    set(_sdk_platform)
    if(MSVC)
        # Çalışma zamanı motorla aynı olmalı (/MD ya da /MDd); script DLL'leri
        # motorun ve bağımlılıkların içe aktarım kütüphanelerine bağlanır.
        set(_sdk_platform "option $<IF:$<CONFIG:Debug>,/MDd,/MD>
lib $<TARGET_LINKER_FILE:MyEngineRuntime>")
        foreach(_lib IN ITEMS SDL2::SDL2 box2d::box2d)
            if(TARGET ${_lib})
                string(APPEND _sdk_platform "\nlib $<TARGET_LINKER_FILE:${_lib}>")
            endif()
        endforeach()
    endif()
    set(MYENGINE_SCRIPT_SDK_FILE "${CMAKE_BINARY_DIR}/$<CONFIG>/script_sdk.txt")
    file(GENERATE OUTPUT "${MYENGINE_SCRIPT_SDK_FILE}" CONTENT
"# MyEngine script SDK (geliştirme derlemesi; CMake üretir)
version ${PROJECT_VERSION}
std c++17
target ${CMAKE_OSX_DEPLOYMENT_TARGET}
arch $<JOIN:${CMAKE_OSX_ARCHITECTURES},\narch >
include ${CMAKE_SOURCE_DIR}/Engine
system $<JOIN:${_sdk_sys},\nsystem >
define $<JOIN:$<REMOVE_DUPLICATES:$<TARGET_PROPERTY:MyEngineRuntime,INTERFACE_COMPILE_DEFINITIONS>>,\ndefine >
option $<JOIN:$<TARGET_PROPERTY:MyEngineRuntime,INTERFACE_COMPILE_OPTIONS>,\noption >
link $<JOIN:$<TARGET_PROPERTY:MyEngineRuntime,INTERFACE_LINK_OPTIONS>,\nlink >
${_sdk_platform}
")
    if(NOT MYENGINE_DIST)
        set_property(SOURCE Editor/Tools/ScriptBuilder.cpp APPEND PROPERTY COMPILE_DEFINITIONS
            MYENGINE_DEV_SCRIPT_SDK="${MYENGINE_SCRIPT_SDK_FILE}")
    endif()
else()
    message(STATUS "Gömülü oyun: ${MYENGINE_EMBEDDED_GAME_DIR}")
    if(MYENGINE_BUILD_EDITOR)
        add_executable(MyEngine Apps/Editor/main.cpp ${MYENGINE_EMBEDDED_GAME_SCRIPTS})
    else()
        add_executable(MyEngine Apps/Player/main.cpp ${MYENGINE_EMBEDDED_GAME_SCRIPTS})
    endif()
    target_include_directories(MyEngine PRIVATE "${MYENGINE_EMBEDDED_GAME_DIR}/Scripts")
    get_filename_component(_embedded_game "${MYENGINE_EMBEDDED_GAME_DIR}" NAME)
    target_compile_definitions(MyEngine PRIVATE MYENGINE_EMBEDDED_GAME="${_embedded_game}")
    target_link_libraries(MyEngine PRIVATE MyEngineRuntime)
endif()
if(MYENGINE_BUILD_EDITOR)
    target_link_libraries(MyEngine PRIVATE myengine_editor)
endif()
target_compile_definitions(MyEngine PRIVATE MYENGINE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(MYENGINE_IPO_SUPPORTED)
    set_property(TARGET MyEngine PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
endif()

# ---- Motor verileri (uygulamanın içine giren salt-okunur dosyalar) ------------
# Editör fontları ve proje şablonları. Paketlenmiş uygulamada
# Resources/engine/ altına aynı göreli yollarla girer (PlatformPaths::
# engineDataDirectory); geliştirmede kaynak ağacından okunur.
# Örnek oyunun varlıkları (Windows paketi örnek oyunla açılır).
file(GLOB_RECURSE MYENGINE_CONTENT_FILES CONFIGURE_DEPENDS "${MYENGINE_EMBEDDED_GAME_DIR}/*")
list(FILTER MYENGINE_CONTENT_FILES EXCLUDE REGEX "/\\.[^/]+$")
list(FILTER MYENGINE_CONTENT_FILES EXCLUDE REGEX "/\\.myengine/")
list(FILTER MYENGINE_CONTENT_FILES EXCLUDE REGEX "/imgui\\.ini$")
list(FILTER MYENGINE_CONTENT_FILES EXCLUDE REGEX "/Scripts/")

if(APPLE)
    # Uygulama ikonu (tools/make_icon.cpp çizer): editör ve oyun çalıştırıcısı.
    set_source_files_properties("${CMAKE_SOURCE_DIR}/cmake/AppIcon.icns" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources")
    if(NOT MYENGINE_SCRIPT_HOST)
        target_sources(MyEngine PRIVATE "${CMAKE_SOURCE_DIR}/cmake/AppIcon.icns")
    endif()
    set_target_properties(MyEngine PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "MyEngine 2D"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.myengine.2d"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/cmake/Info.plist.in"
        BUILD_RPATH "/opt/homebrew/lib"
        INSTALL_RPATH "@executable_path/../Frameworks"
    )

    # Motor verileri MyEngine.app/Contents/Resources/engine/ altına, göreli
    # klasör yapısı korunarak. (Kaynak dosya özelliği yerine kopyalama:
    # şablondaki .cpp'ler örnek oyunun derlenen script'leriyle aynı dosyalar.)
    add_custom_command(TARGET MyEngine POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -rf
                "$<TARGET_BUNDLE_CONTENT_DIR:MyEngine>/Resources/engine"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/Assets/fonts"
                "$<TARGET_BUNDLE_CONTENT_DIR:MyEngine>/Resources/engine/Assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/templates"
                "$<TARGET_BUNDLE_CONTENT_DIR:MyEngine>/Resources/engine/templates"
        VERBATIM)

    install(TARGETS MyEngine BUNDLE DESTINATION .)
    install(CODE [[
        include(BundleUtilities)
        set(bundle "${CMAKE_INSTALL_PREFIX}/MyEngine.app")
        if(EXISTS "${bundle}")
            fixup_bundle("${bundle}" "" "/opt/homebrew/lib")
            execute_process(COMMAND /usr/bin/codesign --force --deep --sign - "${bundle}")
        endif()
    ]])
elseif(WIN32)
    # Visual Studio'da F5 editörü proje kökünde açar.
    set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT MyEngine)
    set_target_properties(MyEngine PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(MSVC)
        # Release'te konsol penceresi açılmaz: editörün günlükleri Konsol
        # panelindedir, dışa aktarılan oyunlar da penceresiz başlar. main()
        # SDL_MAIN_HANDLED ile tanımlıdır; giriş noktası yine main'dir.
        target_link_options(MyEngine PRIVATE
            "$<$<CONFIG:Release,MinSizeRel>:/SUBSYSTEM:WINDOWS>"
            "$<$<CONFIG:Release,MinSizeRel>:/ENTRY:mainCRTStartup>")
    endif()

    # Taşınabilir paket (tools/windows/MyEngine.ps1 -Mode package):
    #   MyEngine.exe + MyEngineCore.dll + bağımlılık DLL'leri + MSVC çalışma
    #   zamanı; engine\ altında proje şablonları, editör fontları, oyun
    #   çalıştırıcısı (dışa aktarılan oyunların temeli, DLL'leriyle) ve lisanslar.
    #   engine\sdk (script başlıkları ve .lib'ler) betik tarafından eklenir.
    # Paketi açan kişinin hiçbir şey kurması gerekmez; kendi C++ script'lerini
    # derlemek için yalnız Visual Studio Build Tools gerekir.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    include(InstallRequiredSystemLibraries)
    if(MYENGINE_SCRIPT_HOST)
        install(TARGETS MyEngine MyEngineRuntime RUNTIME DESTINATION .)
        install(DIRECTORY "$<TARGET_FILE_DIR:MyEngine>/" DESTINATION .
                FILES_MATCHING PATTERN "*.dll")
        install(TARGETS MyEnginePlayer RUNTIME DESTINATION engine/player)
        install(DIRECTORY "$<TARGET_FILE_DIR:MyEngine>/" DESTINATION engine/player
                FILES_MATCHING PATTERN "*.dll")
        if(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
            install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION engine/player)
        endif()
        install(DIRECTORY templates/ DESTINATION engine/templates
                PATTERN ".myengine" EXCLUDE PATTERN ".DS_Store" EXCLUDE PATTERN "imgui.ini" EXCLUDE)
        install(DIRECTORY Assets/fonts/ DESTINATION engine/Assets/fonts)
        install(FILES cmake/THIRD_PARTY.txt DESTINATION engine/LICENSES)
        install(DIRECTORY cmake/licenses/ DESTINATION engine/LICENSES
                FILES_MATCHING PATTERN "*-LICENSE.txt")
        install(FILES tools/windows/BENIOKU.txt DESTINATION .)
    else()
        install(TARGETS MyEngine RUNTIME DESTINATION .)
        # vcpkg derlemede bağımlılık DLL'lerini exe'nin yanına kopyalar.
        install(DIRECTORY "$<TARGET_FILE_DIR:MyEngine>/" DESTINATION .
                FILES_MATCHING PATTERN "*.dll")
        foreach(asset IN LISTS MYENGINE_CONTENT_FILES)
            file(RELATIVE_PATH asset_rel "${MYENGINE_EMBEDDED_GAME_DIR}" "${asset}")
            get_filename_component(asset_dir "${asset_rel}" DIRECTORY)
            if(NOT asset_dir)
                set(asset_dir ".")
            endif()
            install(FILES "${asset}" DESTINATION "${asset_dir}")
        endforeach()
        install(DIRECTORY Assets/fonts/ DESTINATION Assets/fonts)
        install(FILES tools/windows/BENIOKU.txt DESTINATION .)
    endif()
else()
    install(TARGETS MyEngine RUNTIME DESTINATION bin)
endif()

# ---- Headless regression tests ---------------------------------------------
if(BUILD_TESTING)
    add_executable(MyEngineImageFailureTests tests/test_image_failure.cpp)
    target_link_libraries(MyEngineImageFailureTests PRIVATE MyEngineRuntime)
    add_test(NAME image_allocation_failures COMMAND MyEngineImageFailureTests)
    set_tests_properties(image_allocation_failures PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineReliabilityTests tests/test_reliability.cpp)
    target_link_libraries(MyEngineReliabilityTests PRIVATE MyEngineRuntime)
    add_test(NAME reliability COMMAND MyEngineReliabilityTests)
    set_tests_properties(reliability PROPERTIES TIMEOUT 60 LABELS "headless")
    add_executable(MyEngineSystemSchedulerTests tests/test_system_scheduler.cpp)
    target_link_libraries(MyEngineSystemSchedulerTests PRIVATE MyEngineRuntime)
    add_test(NAME system_scheduler COMMAND MyEngineSystemSchedulerTests)
    add_test(NAME system_scheduler_serial COMMAND MyEngineSystemSchedulerTests)
    set_tests_properties(system_scheduler PROPERTIES TIMEOUT 60 LABELS "headless"
        ENVIRONMENT "MYENGINE_WORKERS=4")
    set_tests_properties(system_scheduler_serial PROPERTIES TIMEOUT 60 LABELS "headless"
        ENVIRONMENT "MYENGINE_WORKERS=1")

    add_executable(MyEngineRuntimeLifecycleTests tests/test_runtime_lifecycle.cpp)
    target_link_libraries(MyEngineRuntimeLifecycleTests PRIVATE MyEngineRuntime)
    add_test(NAME runtime_lifecycle COMMAND MyEngineRuntimeLifecycleTests)
    set_tests_properties(runtime_lifecycle PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineRuntimeWindowChecks tests/runtime_window_checks.cpp)
    target_link_libraries(MyEngineRuntimeWindowChecks PRIVATE MyEngineRuntime)
    if(MYENGINE_ENABLE_OPENGL AND NOT WIN32)
        add_executable(MyEngineGLInitFailureChecks tests/gl_init_failure_checks.cpp)
        target_link_libraries(MyEngineGLInitFailureChecks PRIVATE MyEngineRuntime)
    endif()

    add_executable(MyEngineRenderGraphTests tests/test_render_graph.cpp)
    target_link_libraries(MyEngineRenderGraphTests PRIVATE MyEngineRuntime)
    add_test(NAME render_graph COMMAND MyEngineRenderGraphTests)
    set_tests_properties(render_graph PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineRenderExtractTests tests/test_render_extract.cpp)
    target_link_libraries(MyEngineRenderExtractTests PRIVATE MyEngineRuntime)
    add_test(NAME render_extract COMMAND MyEngineRenderExtractTests)
    set_tests_properties(render_extract PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineRenderWorldTests tests/test_render_world.cpp)
    target_link_libraries(MyEngineRenderWorldTests PRIVATE MyEngineRuntime)
    add_test(NAME render_world COMMAND MyEngineRenderWorldTests)
    set_tests_properties(render_world PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineV2ResourceTests tests/test_v2_resources.cpp)
    target_link_libraries(MyEngineV2ResourceTests PRIVATE MyEngineRuntime)
    add_test(NAME render_v2_resources COMMAND MyEngineV2ResourceTests)

    add_executable(MyEngineAsyncReadbackTests tests/test_async_readback.cpp)
    target_link_libraries(MyEngineAsyncReadbackTests PRIVATE MyEngineRuntime)
    add_test(NAME render_async_readback COMMAND MyEngineAsyncReadbackTests)
    set_tests_properties(render_v2_resources render_async_readback PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineRenderLifetimeTests tests/test_render_lifetime.cpp)
    target_link_libraries(MyEngineRenderLifetimeTests PRIVATE MyEngineRuntime)
    add_test(NAME render_lifetime COMMAND MyEngineRenderLifetimeTests)
    set_tests_properties(render_lifetime PROPERTIES TIMEOUT 30 LABELS "headless")
    add_executable(MyEngineLightGridTests tests/test_light_grid.cpp)
    target_include_directories(MyEngineLightGridTests PRIVATE "${CMAKE_SOURCE_DIR}/Engine" "${CMAKE_SOURCE_DIR}/ThirdParty")
    if(TARGET glm::glm)
        target_link_libraries(MyEngineLightGridTests PRIVATE glm::glm)
    endif()
    if(MYENGINE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(MyEngineLightGridTests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(MyEngineLightGridTests PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME render_light_grid COMMAND MyEngineLightGridTests)
    add_executable(MyEngineYSortTests tests/test_y_sort.cpp)
    add_executable(MyEngineBufferRangeTests tests/test_buffer_ranges.cpp)
    add_executable(MyEngineBenchThermalTests tests/test_bench_thermal.cpp)
    add_test(NAME render_bench_thermal COMMAND MyEngineBenchThermalTests)
    set_tests_properties(render_bench_thermal PROPERTIES TIMEOUT 30 LABELS "headless")
    target_include_directories(MyEngineBufferRangeTests PRIVATE "${CMAKE_SOURCE_DIR}/Engine")
    add_test(NAME render_buffer_ranges COMMAND MyEngineBufferRangeTests)
    set_tests_properties(render_buffer_ranges PROPERTIES TIMEOUT 30 LABELS "headless")
    if(MYENGINE_ENABLE_VULKAN)
        add_executable(MyEngineVulkanStateTests tests/test_vulkan_state.cpp)
        target_include_directories(MyEngineVulkanStateTests PRIVATE "${CMAKE_SOURCE_DIR}/Engine")
        target_link_libraries(MyEngineVulkanStateTests PRIVATE Vulkan::Headers)
        add_test(NAME render_vulkan_state COMMAND MyEngineVulkanStateTests)
        set_tests_properties(render_vulkan_state PROPERTIES TIMEOUT 30 LABELS "headless")
    endif()
    if(MYENGINE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        foreach(_range_test MyEngineBufferRangeTests MyEngineVulkanStateTests MyEngineBenchThermalTests)
            if(TARGET ${_range_test})
                target_compile_options(${_range_test} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
                target_link_options(${_range_test} PRIVATE -fsanitize=address,undefined)
            endif()
        endforeach()
    endif()
    target_include_directories(MyEngineYSortTests PRIVATE "${CMAKE_SOURCE_DIR}/Engine")
    if(MYENGINE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(MyEngineYSortTests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(MyEngineYSortTests PRIVATE -fsanitize=address,undefined)
    endif()
    add_test(NAME render_y_sort COMMAND MyEngineYSortTests)
    add_executable(MyEngineCoreTests tests/test_v3.cpp)
    target_link_libraries(MyEngineCoreTests PRIVATE myengine_editor MyEngineRuntime)
    target_compile_definitions(MyEngineCoreTests PRIVATE
        MYENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME engine_core COMMAND MyEngineCoreTests)

    add_executable(MyEngineExporterTests tests/test_exporter.cpp)
    target_link_libraries(MyEngineExporterTests PRIVATE myengine_editor MyEngineRuntime)
    add_test(NAME game_exporter COMMAND MyEngineExporterTests)

    add_executable(MyEngineScriptBuilderTests tests/test_scripts.cpp)
    target_link_libraries(MyEngineScriptBuilderTests PRIVATE myengine_editor)
    target_compile_definitions(MyEngineScriptBuilderTests PRIVATE
        MYENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    if(APPLE)
        # Oyun gibi script host: tests/sdk/KitchenSink.cpp modülü bu sürece
        # yüklenir; motorun bütün sembolleri (kullanılmayanlar da) dışa açık olmalı.
        target_link_libraries(MyEngineScriptBuilderTests PRIVATE
            "$<LINK_LIBRARY:WHOLE_ARCHIVE,MyEngineRuntime>")
        set_target_properties(MyEngineScriptBuilderTests PROPERTIES ENABLE_EXPORTS ON)
        target_link_options(MyEngineScriptBuilderTests PRIVATE "LINKER:-export_dynamic"
                            ${MYENGINE_SCRIPT_HOST_FORCE_LOAD})
    else()
        target_link_libraries(MyEngineScriptBuilderTests PRIVATE MyEngineRuntime)
    endif()
    add_test(NAME script_builder COMMAND MyEngineScriptBuilderTests)

    add_executable(MyEngineGameplayTests tests/test_gameplay.cpp)
    target_link_libraries(MyEngineGameplayTests PRIVATE MyEngineRuntime)
    add_test(NAME gameplay_layer COMMAND MyEngineGameplayTests)

    # Mimari geçişin güvenlik ağı: serileştirici altın dosyaları + sistem sırası.
    add_executable(MyEngineBaselineTests tests/test_baseline.cpp)
    target_link_libraries(MyEngineBaselineTests PRIVATE myengine_editor MyEngineRuntime)
    target_compile_definitions(MyEngineBaselineTests PRIVATE
        MYENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME baseline COMMAND MyEngineBaselineTests)

    add_executable(MyEngineSceneCorrectnessTests tests/test_scene_correctness.cpp)
    target_link_libraries(MyEngineSceneCorrectnessTests PRIVATE myengine_editor MyEngineRuntime)
    target_compile_definitions(MyEngineSceneCorrectnessTests PRIVATE
        MYENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME scene_correctness COMMAND MyEngineSceneCorrectnessTests)

    # Editörün pencere açmadan denenebilen parçaları (C5.3: sahne testlerinden ayrıldı).
    add_executable(MyEngineEditorTests tests/test_editor.cpp)
    target_link_libraries(MyEngineEditorTests PRIVATE myengine_editor MyEngineRuntime)
    target_compile_definitions(MyEngineEditorTests PRIVATE
        MYENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME editor_tools COMMAND MyEngineEditorTests)

    add_executable(MyEngineEditorDocumentTests tests/test_editor_documents.cpp)
    target_link_libraries(MyEngineEditorDocumentTests PRIVATE myengine_editor MyEngineRuntime)
    add_test(NAME editor_documents COMMAND MyEngineEditorDocumentTests)
    set_tests_properties(editor_documents PROPERTIES TIMEOUT 30 LABELS "headless"
        ENVIRONMENT "MYENGINE_EDITOR_NO_PERSIST=1;MYENGINE_NO_ERROR_DIALOGS=1")
    if(APPLE)
        add_executable(MyEngineNativeMenuChecks tests/native_menu_checks.mm)
        set_source_files_properties(tests/native_menu_checks.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(MyEngineNativeMenuChecks PRIVATE myengine_editor MyEngineRuntime)
    endif()

    # Güvenilmeyen içerik okuyucularının fuzz hedefleri (C5.2). Varsayılan:
    # her derleyicide çalışan mutasyon sürücüsü; ctest kısa bir duman koşusu
    # yapar. MYENGINE_LIBFUZZER=ON: clang'in libFuzzer'ıyla (uzun koşular).
    option(MYENGINE_LIBFUZZER "Fuzz hedeflerini libFuzzer ile derle (-fsanitize=fuzzer)" OFF)
    # tests/fuzz/corpus: bir kez bulunmuş hataların girdileri (her koşuda yeniden denenir).
    set(_fuzz_seeds_scene "${CMAKE_SOURCE_DIR}/tests/fuzz/corpus/scene" "${CMAKE_SOURCE_DIR}/tests/golden"
                          "${CMAKE_SOURCE_DIR}/templates/sonfener/prefabs")
    set(_fuzz_seeds_pak)
    set(_fuzz_seeds_project "${CMAKE_SOURCE_DIR}/templates/sonfener/project.json"
                            "${CMAKE_SOURCE_DIR}/templates/empty/project.json")
    foreach(_fuzz IN ITEMS scene pak project)
        if(MYENGINE_LIBFUZZER)
            add_executable(MyEngineFuzz_${_fuzz} tests/fuzz/fuzz_${_fuzz}.cpp)
            target_compile_options(MyEngineFuzz_${_fuzz} PRIVATE -fsanitize=fuzzer)
            target_link_options(MyEngineFuzz_${_fuzz} PRIVATE -fsanitize=fuzzer)
        else()
            add_executable(MyEngineFuzz_${_fuzz} tests/fuzz/fuzz_${_fuzz}.cpp tests/fuzz/FuzzDriver.cpp)
            add_test(NAME fuzz_${_fuzz} COMMAND MyEngineFuzz_${_fuzz} --iterations 3000 ${_fuzz_seeds_${_fuzz}})
            set_tests_properties(fuzz_${_fuzz} PROPERTIES TIMEOUT 120 LABELS "headless")
        endif()
        target_link_libraries(MyEngineFuzz_${_fuzz} PRIVATE MyEngineRuntime)
    endforeach()

    # Backend'ler arasi gorsel esitlik araci (pencere gerektirdigi icin
    # ctest'e bagli degildir; tools/rhi_parity.sh ile calistirilir).
    add_executable(MyEngineRhiParity tests/rhi_parity.cpp)
    target_link_libraries(MyEngineRhiParity PRIVATE MyEngineRuntime)

    add_executable(MyEngineRenderTests tests/render_correctness.cpp)
    target_link_libraries(MyEngineRenderTests PRIVATE MyEngineRuntime)
    target_sources(MyEngineRenderTests PRIVATE tests/imgui_font_checks.cpp Editor/ImGuiBackend/ImGuiBackend.cpp)
    target_include_directories(MyEngineRenderTests PRIVATE "${CMAKE_SOURCE_DIR}")
    target_link_libraries(MyEngineRenderTests PRIVATE myengine_imgui)
    if(MYENGINE_ENABLE_METAL)
        set_source_files_properties(tests/metal_bloom_checks.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_sources(MyEngineRenderTests PRIVATE tests/metal_bloom_checks.mm tests/metal_imgui_checks.cpp
            Editor/ImGuiBackend/ImGuiBackendMetal.mm)
    endif()

    # Örnek oyun (Son Fener) uçtan uca: script'leri teste derlenir, pencere
    # açmadan klavye olaylarıyla oynanır (menü → üç bölüm → son; hareket hissi,
    # kontrol noktası, düşmanlar, bulmacalar, duraklatma).
    set(MYENGINE_SONFENER_DIR "${CMAKE_SOURCE_DIR}/templates/sonfener")
    file(GLOB MYENGINE_SONFENER_SCRIPTS CONFIGURE_DEPENDS "${MYENGINE_SONFENER_DIR}/Scripts/*.cpp")
    add_executable(MyEngineRuntimeSoak tests/runtime_soak.cpp ${MYENGINE_SONFENER_SCRIPTS})
    target_include_directories(MyEngineRuntimeSoak PRIVATE "${MYENGINE_SONFENER_DIR}/Scripts")
    target_link_libraries(MyEngineRuntimeSoak PRIVATE MyEngineRuntime)
    add_executable(MyEngineSonFenerTests tests/test_sonfener.cpp ${MYENGINE_SONFENER_SCRIPTS})
    target_include_directories(MyEngineSonFenerTests PRIVATE "${MYENGINE_SONFENER_DIR}/Scripts")
    target_link_libraries(MyEngineSonFenerTests PRIVATE MyEngineRuntime)
    add_test(NAME sonfener COMMAND MyEngineSonFenerTests)
    set_tests_properties(sonfener PROPERTIES WORKING_DIRECTORY "${MYENGINE_SONFENER_DIR}"
                         TIMEOUT 120 LABELS "headless")

    # Katman kuralı (tools/check_layers.py --strict): hiçbir ihlal kabul edilmez.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME qa_runner COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_qa.py")
        set_tests_properties(qa_runner PROPERTIES TIMEOUT 30 LABELS "headless")
        add_test(NAME render_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_render_report.py")
        add_test(NAME render_performance_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_render_performance.py")
        add_test(NAME vulkan_scene_selection_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_vulkan_scene_select.py")
        set_tests_properties(vulkan_scene_selection_report PROPERTIES TIMEOUT 30 LABELS "headless")
        add_test(NAME metal_scene_comparison_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_metal_scene_compare.py")
        set_tests_properties(metal_scene_comparison_report PROPERTIES TIMEOUT 30 LABELS "headless")
        add_test(NAME render_frontier_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_render_frontier.py")
        add_test(NAME vulkan_comparison_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_vulkan_compare.py")
        add_test(NAME render_checks_report COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/test_render_checks.py")
        set_tests_properties(render_report render_performance_report render_frontier_report vulkan_comparison_report render_checks_report PROPERTIES TIMEOUT 30 LABELS "headless")
        add_test(NAME architecture_layers
                 COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/check_layers.py" --strict)
        set_tests_properties(architecture_layers PROPERTIES TIMEOUT 60 LABELS "headless")
        # Script API başvurusu başlık yorumlarıyla aynı mı (tools/make_api_doc.py; C5.4).
        add_test(NAME api_doc
                 COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/make_api_doc.py" --check)
        set_tests_properties(api_doc PROPERTIES TIMEOUT 60 LABELS "headless")
        # Oyun çalıştırıcısında editör/ImGui sembolü, script SDK'sında başlığı yok
        # (tools/check_player.py). Windows'ta nm olmadığından yalnız macOS/Linux.
        if(MYENGINE_SCRIPT_HOST AND NOT WIN32)
            add_test(NAME game_purity
                     COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/check_player.py"
                             --player "$<TARGET_FILE:MyEnginePlayer>"
                             --sdk "${MYENGINE_SCRIPT_SDK_FILE}"
                             --out "${CMAKE_BINARY_DIR}/sdk_check")
            set_tests_properties(game_purity PROPERTIES TIMEOUT 120 LABELS "headless")
        endif()
    endif()

    set_tests_properties(engine_core game_exporter gameplay_layer scene_correctness
        editor_tools baseline PROPERTIES
        TIMEOUT 60
        LABELS "headless"
    )
    # Gerçek derleyiciyle birkaç derleme yapar; Windows'ta MSVC ortamının
    # kurulması her derlemeye saniyeler ekler (60 sn sınırına dayanıyordu).
    set_tests_properties(script_builder PROPERTIES TIMEOUT 180 LABELS "headless")

    if(WIN32)
        # Uygulamalarla aynı UTF-8 kod sayfası (Türkçe karakterli yollar) ve
        # hata anında pencere açmadan çıkış (tests/windows_test_init.cpp).
        foreach(_test IN ITEMS MyEngineSystemSchedulerTests MyEngineImageFailureTests MyEngineReliabilityTests MyEngineCoreTests MyEngineExporterTests
                MyEngineScriptBuilderTests MyEngineGameplayTests MyEngineBaselineTests
                MyEngineSceneCorrectnessTests MyEngineEditorTests MyEngineEditorDocumentTests MyEngineRhiParity
                MyEngineSonFenerTests MyEngineRuntimeSoak MyEngineRuntimeWindowChecks MyEngineRenderTests
                MyEngineRuntimeLifecycleTests MyEngineRenderGraphTests MyEngineRenderExtractTests
                MyEngineRenderWorldTests MyEngineV2ResourceTests MyEngineAsyncReadbackTests
                MyEngineRenderLifetimeTests MyEngineLightGridTests MyEngineYSortTests
                MyEngineBufferRangeTests MyEngineBenchThermalTests
                MyEngineFuzz_scene MyEngineFuzz_pak MyEngineFuzz_project)
            target_sources(${_test} PRIVATE tests/windows_test_init.cpp
                                            "${CMAKE_SOURCE_DIR}/cmake/windows.manifest")
        endforeach()
    endif()
endif()

# ---- Render ölçüm aracı -----------------------------------------------------
# Geçti/kaldı testi değildir, ctest'e bağlı değildir. Ölçüm yalnız Release'te
# anlamlı olduğundan BUILD_TESTING kapalı olan mac-release'te de derlenir.
if(MYENGINE_BUILD_BENCH)
    add_executable(MyEngineFrontierBench tests/render_frontier_bench.cpp)
    target_link_libraries(MyEngineFrontierBench PRIVATE MyEngineRuntime)
    if(APPLE)
        target_sources(MyEngineFrontierBench PRIVATE tests/bench_thermal_mac.mm)
        set_source_files_properties(tests/bench_thermal_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(MyEngineFrontierBench PRIVATE "-framework Foundation")
    endif()
    add_executable(MyEngineRenderBench tests/render_bench.cpp)
    target_link_libraries(MyEngineRenderBench PRIVATE MyEngineRuntime)
    if(WIN32)
        target_sources(MyEngineRenderBench PRIVATE "${CMAKE_SOURCE_DIR}/cmake/windows.manifest")
    endif()
    if(APPLE)
        target_sources(MyEngineRenderBench PRIVATE tests/bench_front_mac.mm tests/bench_thermal_mac.mm)
        set_source_files_properties(tests/bench_front_mac.mm PROPERTIES COMPILE_OPTIONS
            "-fobjc-arc;-Wno-deprecated-declarations")
        target_compile_definitions(MyEngineRenderBench PRIVATE MYENGINE_BENCH_FRONT=1)
        target_link_libraries(MyEngineRenderBench PRIVATE "-framework AppKit" "-framework Foundation")
    endif()
endif()

# ---- Shader denetleyicisi -----------------------------------------------------
# .shader dosyasını derler; hataları satır numarasıyla yazar ve isteğe göre
# üretilen GLSL 450 / GLSL 330 / MSL çıktısını gösterir (tools/shaderc.cpp).
add_executable(MyEngineShaderc tools/shaderc.cpp)
target_link_libraries(MyEngineShaderc PRIVATE MyEngineRuntime)
if(WIN32)
    target_sources(MyEngineShaderc PRIVATE "${CMAKE_SOURCE_DIR}/cmake/windows.manifest")
endif()
