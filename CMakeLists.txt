cmake_minimum_required(VERSION 3.16)
project(DivaExtendRecomp C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# El código generado depende de la aritmética de MIPS: enteros que desbordan y
# memoria accedida con cualquier tipo.
add_compile_options(-fno-sanitize=undefined -fwrapv -fno-strict-aliasing)
# Sin información de depuración ni rutas absolutas en los objetos: el paquete lleva el runtime y el
# host compilados, y si no, llevarían las carpetas (y el usuario de Windows) de quien lo arma.
# DIVAEX_PROFILE vuelve a poner -g en sus objetivos.
add_compile_options(-g0 "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")

# psprecomp: de momento la copia parcheada en refs/ (ver patches/). Más adelante,
# un submódulo en third_party/psprecomp.
set(PSPRECOMP_DIR "${CMAKE_SOURCE_DIR}/refs/Rhalekey_psprecomp-diva" CACHE PATH "psprecomp")
set(PSPRECOMP_REAL_THREADS ON CACHE BOOL "El juego necesita hilos reales" FORCE)
option(PSPRECOMP_GUEST_PARALLEL "Registros PSP por hilo (TLS) sin bâton de CPU" OFF)
if(PSPRECOMP_GUEST_PARALLEL)
    add_compile_definitions(PSPRECOMP_GUEST_PARALLEL)
endif()
add_subdirectory(${PSPRECOMP_DIR} psprecomp)
option(PSPRECOMP_GUEST_FIBERS "Hilos invitados como fibras en un solo hilo de CPU" OFF)
if(PSPRECOMP_GUEST_FIBERS)
    target_compile_definitions(psprecomp PRIVATE PSPRECOMP_GUEST_FIBERS)
endif()

# Ícono del launcher y del juego (assets/icono.ico, de scripts/icono.py) como recurso de Windows.
# Lo compila «zig rc»; el Python del toolchain está junto a zcc.cmd.
if(WIN32)
get_filename_component(DIVAEX_TC_DIR "${CMAKE_C_COMPILER}" DIRECTORY)
set(DIVAEX_ICON_RES "${CMAKE_BINARY_DIR}/icono.res")
add_custom_command(OUTPUT ${DIVAEX_ICON_RES}
    COMMAND "${DIVAEX_TC_DIR}/python.exe" -m ziglang rc /fo "${DIVAEX_ICON_RES}" icono.rc
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/src/recursos"
    DEPENDS "${CMAKE_SOURCE_DIR}/src/recursos/icono.rc" "${CMAKE_SOURCE_DIR}/assets/icono.ico"
    VERBATIM)
set_source_files_properties(${DIVAEX_ICON_RES} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
endif()

# Launcher (Win32 nativo): pide la ISO, prepara el juego, edita settings.ini y lo lanza.
if(WIN32)
    add_executable(diva_launcher WIN32 src/launcher/launcher.c src/launcher/dlc_lib.c src/host/settings.c src/dlc/dlc.c src/lang/lang.c src/lang/font.c src/lang/png.c src/lang/cpk.c src/lang/image.c ${DIVAEX_ICON_RES})
    target_compile_definitions(diva_launcher PRIVATE UNICODE _UNICODE)
    # zig cc ignora el -mwindows que pone WIN32: sin el subsistema explícito sale una terminal al abrirlo
    target_link_options(diva_launcher PRIVATE -municode -Wl,--subsystem,windows)
    target_link_libraries(diva_launcher PRIVATE comdlg32 shell32 bcrypt user32 gdi32 ole32 windowscodecs uuid urlmon)
endif()

# Prueba de src/dlc (ctest, o test_dlc <carpeta> para revisar .EDAT reales).
enable_testing()
add_executable(test_dlc src/dlc/test_dlc.c src/dlc/dlc.c)
add_test(NAME dlc COMMAND test_dlc)
add_executable(test_lang src/lang/test_lang.c src/lang/lang.c)
add_test(NAME lang COMMAND test_lang)
add_executable(test_font src/lang/test_font.c src/lang/font.c src/lang/lang.c)
add_test(NAME font COMMAND test_font)
add_executable(test_png src/lang/test_png.c src/lang/png.c src/lang/cpk.c src/lang/image.c)
add_test(NAME png COMMAND test_png)

# C generado desde tu EBOOT: nunca va a git.
set(DIVAEX_GEN_DIR "${CMAKE_SOURCE_DIR}/build/generated" CACHE PATH "C generado")
file(GLOB DIVAEX_GEN CONFIGURE_DEPENDS "${DIVAEX_GEN_DIR}/*.c")

# JIT experimental (DIVAEX_JIT=1): en aarch64 ejecuta el invitado; en el resto
# los archivos compilan pero el host no lo activa. No sustituye al recompilado:
# los thunks de importación siguen entrando por psp_dispatch.
set(DIVAEX_JIT_DIR "${CMAKE_SOURCE_DIR}/jit")
set(DIVAEX_JIT_SOURCES "${DIVAEX_JIT_DIR}/jit_a64.c" "${DIVAEX_JIT_DIR}/jit_glue.c")

# DIVAEX_TRACE=ON: traza y perfil de funciones (más lento; build aparte).
option(DIVAEX_TRACE "Compilar el código generado con PSPRECOMP_TRACE" OFF)

if(DIVAEX_GEN)
    # El código generado, compilado una vez y enlazado en las variantes del ejecutable.
    add_library(divaex_gen OBJECT ${DIVAEX_GEN})
    target_include_directories(divaex_gen PRIVATE "${DIVAEX_GEN_DIR}")
    target_link_libraries(divaex_gen PRIVATE psprecomp)
    set_source_files_properties(${DIVAEX_GEN} PROPERTIES
        COMPILE_OPTIONS "-O2;-w"
        COMPILE_DEFINITIONS "$<$<NOT:$<BOOL:${DIVAEX_TRACE}>>:PSPRECOMP_FAST_MEMORY>;$<$<BOOL:${DIVAEX_TRACE}>:PSPRECOMP_TRACE>")
    # The dispatch table is 300k lines of registration calls and a function
    # pointer each. Optimizing it takes minutes and gigabytes, and buys nothing:
    # -O0 emits it as written.
    set_source_files_properties("${DIVAEX_GEN_DIR}/divaex_register.c" PROPERTIES
        COMPILE_OPTIONS "-O0;-w")

    # DIVAEX_PROFILE=ON: símbolos (.pdb) para el perfilador por muestreo (DIVAEX_SAMPLE=<ms>).
    option(DIVAEX_PROFILE "Compilar con símbolos para perfilar" OFF)
    if(DIVAEX_PROFILE)
        target_compile_options(divaex_gen PRIVATE -g)
    endif()

    function(divaex_game name)
        if(WIN32)
            set(DIVAEX_HOST_EXTRA ${DIVAEX_ICON_RES})
            set(DIVAEX_HOST_LIBS psprecomp winmm gdi32 user32 dbghelp)
        else()
            set(DIVAEX_HOST_EXTRA "")
            set(DIVAEX_HOST_LIBS psprecomp)
        endif()
        add_executable(${name} src/host/main.c src/host/audio_out.c src/host/settings.c src/host/sampler.c
                       src/host/jit_host.c ${DIVAEX_JIT_SOURCES} ${DIVAEX_HOST_EXTRA}
                       $<TARGET_OBJECTS:divaex_gen>)
        target_include_directories(${name} PRIVATE "${DIVAEX_GEN_DIR}" "${DIVAEX_JIT_DIR}")
        target_link_libraries(${name} PRIVATE ${DIVAEX_HOST_LIBS})
        if(DIVAEX_PROFILE)
            target_compile_options(${name} PRIVATE -g)
            target_link_options(${name} PRIVATE -g)
        endif()
        # Las llamadas del juego se anidan como llamadas del host: la pila del hilo
        # de arranque necesita el mismo tamaño que la de los hilos del juego.
        if(WIN32)
            target_link_options(${name} PRIVATE -Wl,--stack,67108864)
        else()
            target_link_options(${name} PRIVATE -Wl,-z,stack-size=67108864)
        endif()
    endfunction()

    divaex_game(diva_extend)
    # Para pruebas: la misma build sin pedir la GPU dedicada (usa la integrada en
    # un portátil con dos). Solo se compila si se pide: --target diva_extend_igpu.
    divaex_game(diva_extend_igpu)
    set_target_properties(diva_extend_igpu PROPERTIES EXCLUDE_FROM_ALL ON)
    target_compile_definitions(diva_extend_igpu PRIVATE DIVAEX_INTEGRATED_GPU)
endif()
