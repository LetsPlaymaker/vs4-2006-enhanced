# The commit a source tree is at, for the version a program shows
# ("VS4 v.2006 Enhanced 1.0.4 (2cd29b2)"): its short hash, with "+" when files differ from
# it, or "" outside Git. CMake configures again when the commit changes (not
# for changes to the files alone).
function(vs4e_git_commit dir out_var)
  find_package(Git QUIET)
  set(commit "")
  if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short=7 HEAD WORKING_DIRECTORY ${dir}
                    OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE failed)
    if(failed)
      set(commit "")
    else()
      execute_process(COMMAND ${GIT_EXECUTABLE} diff --quiet HEAD -- WORKING_DIRECTORY ${dir}
                      RESULT_VARIABLE changed OUTPUT_QUIET ERROR_QUIET)
      if(changed)
        string(APPEND commit "+")
      endif()
      execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --absolute-git-dir WORKING_DIRECTORY ${dir}
                      OUTPUT_VARIABLE git_dir OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --symbolic-full-name HEAD WORKING_DIRECTORY ${dir}
                      OUTPUT_VARIABLE ref OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      foreach(file HEAD ${ref} packed-refs)
        if(EXISTS ${git_dir}/${file})
          set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${git_dir}/${file})
        endif()
      endforeach()
    endif()
  endif()
  set(${out_var} "${commit}" PARENT_SCOPE)
endfunction()
