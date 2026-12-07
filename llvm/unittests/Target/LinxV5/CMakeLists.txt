include_directories(
  ${CMAKE_SOURCE_DIR}/lib/Target/LinxV5
  ${CMAKE_BINARY_DIR}/lib/Target/LinxV5
  )

set(LLVM_LINK_COMPONENTS
  CodeGen
  Core
  LinxV5CodeGen
  LinxV5Desc
  LinxV5Info
  MC
  Support
  )

add_llvm_target_unittest(LinxV5Tests
  LiveIntervalPressureTest.cpp
  )
