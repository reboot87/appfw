# 插件辅助函数
#
# 架构：
#   插件是 SHARED DLL。PluginLoader 扫描 plugins/ 目录 → LoadLibrary →
#   显式 dlsym("appfw_plugin_entry") + 调用 → 插件 entry 内部调
#   PluginRegistry::registerFactory() 完成自注册。
#
#   统一入口：所有插件必须 #include <foundation/plugin_export.h> +
#   PLUGIN_REGISTER(ClassName, "name", "version")。
#   宏展开为 extern "C" void appfw_plugin_entry()（禁止 name mangling，
#   所有插件导出同名函数）。
#
#   插件 DLL 输出到 bin/plugins/。编译期链接被废弃（会和 PluginLoader 扫描
#   冲突，同一个 DLL 被 Windows 当成两个模块加载两次）。

function(add_core_plugin name)
  add_library(plugin_${name} SHARED ${ARGN})
  target_link_libraries(plugin_${name} PUBLIC foundation::foundation PRIVATE project_options project_sanitizers)
  # SHARED 库在不同平台的输出属性不同：
  #   Windows  → LIBRARY_OUTPUT_DIRECTORY（.dll import lib）+ RUNTIME_OUTPUT_DIRECTORY（.dll）
  #   Linux   → LIBRARY_OUTPUT_DIRECTORY（.so）
  #   macOS   → LIBRARY_OUTPUT_DIRECTORY（.dylib）
  # 多配置生成器（VS / Xcode）会在目录下自动加 Release/Debug 子目录，
  # 单配置生成器（Ninja / Unix Make）不会。用 generator expression 统一。
  #
  # APPFW_PLUGIN_DIR 用 $<TARGET_FILE_DIR:...> 能正确拿到插件 DLL 位置，
  # 无论什么生成器、什么平台。
  set_target_properties(plugin_${name} PROPERTIES
    OUTPUT_NAME "${name}_plugin"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    LIBRARY_OUTPUT_DIRECTORY          "${CMAKE_BINARY_DIR}/bin/plugins"
    RUNTIME_OUTPUT_DIRECTORY          "${CMAKE_BINARY_DIR}/bin/plugins"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE  "${CMAKE_BINARY_DIR}/bin/plugins"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG    "${CMAKE_BINARY_DIR}/bin/plugins"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE  "${CMAKE_BINARY_DIR}/bin/plugins"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG    "${CMAKE_BINARY_DIR}/bin/plugins"
  )
  # 插件 DLL 的实际输出目录由调用方通过 $<TARGET_FILE_DIR:plugin_${name}>
  # 获取（见 add_plugin_test），无需在这里额外设置源文件属性。

  # 若插件源码目录存在 <name>_plugin.json 清单，复制到 DLL 输出目录（同级）。
  # 宿主在 LoadLibrary 前读取清单（版本协商 / list-plugins 不加载 DLL）。
  set(_manifest_src "${CMAKE_CURRENT_SOURCE_DIR}/${name}_plugin.json")
  if(EXISTS "${_manifest_src}")
    add_custom_command(TARGET plugin_${name} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_manifest_src}"
        "$<TARGET_FILE_DIR:plugin_${name}>/${name}_plugin.json"
      COMMENT "Copying ${name} plugin manifest"
      VERBATIM
    )
  endif()
endfunction()

# 插件测试辅助：测试 exe 会拿到 -DAPPFW_PLUGIN_DIR="..."
# （指向插件 DLL 真正所在目录，正确处理 VS 多配置子目录）
# 注意：测试 exe **不**编译期链接插件 DLL —— 纯靠 PluginLoader LoadLibrary，
# 这样才能真正测试插件的"运行时加载"能力。编译期链接会绕过加载逻辑。
function(add_plugin_test plugin test_name)
  add_executable(test_${plugin}_${test_name} ${ARGN})
  target_link_libraries(test_${plugin}_${test_name} PRIVATE
    core::core project_options project_sanitizers
    GTest::gtest_main
  )
  # $<TARGET_FILE_DIR:plugin_${plugin}> 是 CMake generator expression —
  # 自动展开到插件 DLL 的实际输出目录，VS 多配置也能正确拿到 Release/Debug 子目录
  target_compile_definitions(test_${plugin}_${test_name} PRIVATE
    APPFW_PLUGIN_DIR="$<TARGET_FILE_DIR:plugin_${plugin}>")
  # 确保插件 DLL 先构建（Ninja 依赖链），但 exe 不直接链接它
  add_dependencies(test_${plugin}_${test_name} plugin_${plugin})
  add_test(NAME ${plugin}.${test_name} COMMAND test_${plugin}_${test_name})
endfunction()
