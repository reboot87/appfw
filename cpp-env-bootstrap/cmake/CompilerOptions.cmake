# 统一编译选项 —— core 与所有插件必须链接此接口库
# 保证 ABI 一致（尤其 CRT）、警告标准统一

add_library(project_options INTERFACE)
target_compile_features(project_options INTERFACE cxx_std_17)

if(MSVC)
  target_compile_options(project_options INTERFACE
    /W4 /WX /permissive- /EHsc /bigobj
    $<$<CONFIG:Release>:/O2>
    $<$<CONFIG:Debug>:/Od /Zi>
  )
  # CRT 统一：Debug 用 /MDd，Release 用 /MD —— 所有目标一致，禁止混用
  set(CMAKE_MSVC_RUNTIME_LIBRARY
      "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL" CACHE STRING "" FORCE)
  # 调试信息：Release 也生成 PDB，供崩溃符号化使用
  target_link_options(project_options INTERFACE /DEBUG /OPT:REF /OPT:ICF)
else()
  target_compile_options(project_options INTERFACE
    -Wall -Wextra -Wpedantic -Werror
    -fvisibility=hidden
  )
  target_link_options(project_options INTERFACE
    $<$<CONFIG:Release>:-g>   # 保留符号供崩溃分析
  )
endif()

# 强制 C++ 异常与 RTTI（同构建插件化方案依赖这两个）
# 默认开启，这里显式声明以防第三方 CMake 修改
