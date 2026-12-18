add_executable(isola-demo demo/main.cpp)
target_link_libraries(isola-demo PRIVATE isola::isola)
set_target_properties(isola-demo PROPERTIES CXX_EXTENSIONS OFF)

# MinGW: put the compiler's runtime DLLs next to the demo. Windows looks in the program's own folder
# first, so copies that other programs put earlier on PATH (QEMU and Git ship their own, built for a
# different C runtime) cannot be loaded by mistake. Linking the runtime statically would not help:
# the Assimp DLL needs these files too.
if(MINGW)
    get_filename_component(_isola_gcc_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(_dll libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll)
        if(EXISTS "${_isola_gcc_bin}/${_dll}")
            add_custom_command(TARGET isola-demo POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${_isola_gcc_bin}/${_dll}" "$<TARGET_FILE_DIR:isola-demo>"
                VERBATIM)
        endif()
    endforeach()
endif()
