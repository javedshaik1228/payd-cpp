# Strict warnings everywhere, and a sanitizer when PAYD_SANITIZE asks for one.
# CI builds with PAYD_WERROR=ON so a new warning fails the build.
option(PAYD_WERROR "Treat warnings as errors" OFF)

function(payd_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    # getenv and friends are standard C++; MSVC's "use getenv_s" is noise.
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(PAYD_WERROR)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
    if(PAYD_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
    if(PAYD_SANITIZE)
      target_compile_options(${target} PRIVATE -fsanitize=${PAYD_SANITIZE} -fno-omit-frame-pointer)
      target_link_options(${target} PRIVATE -fsanitize=${PAYD_SANITIZE})
    endif()
  endif()
  target_link_libraries(${target} PUBLIC Threads::Threads)
endfunction()
