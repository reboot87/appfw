# 插件注册辅助函数 —— 把重复的插件 CMake 代码收敛到一处

function(add_core_plugin name)
  add_library(plugin_${name} SHARED ${ARGN})
  target_link_libraries(plugin_${name} PRIVATE core::core project_options project_sanitizers)
  set_target_properties(plugin_${name} PROPERTIES
    OUTPUT_NAME "${name}_plugin"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/plugins"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/plugins"
  )
endfunction()

# 插件测试辅助：链接被测插件 + 测试框架
function(add_plugin_test plugin test_name)
  add_executable(test_${plugin}_${test_name} ${ARGN})
  target_link_libraries(test_${plugin}_${test_name} PRIVATE
    core::core plugin_${plugin} project_options project_sanitizers
    GTest::gtest_main
  )
  add_test(NAME ${plugin}.${test_name} COMMAND test_${plugin}_${test_name})
endfunction()
