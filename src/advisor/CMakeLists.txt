# The deterministic advisor (deterministic-advisor DESIGN D-2, D-3): pure C++23 that links no other target, so no Qt
# or libalpm reaches it (REQ-C-001).
add_library(holonight_packages_advisor STATIC
  src/advise.cpp
  src/arch_news_rule.cpp
  src/change_index.h
  src/change_index.cpp
  src/level.cpp
  src/news_tokenizer.cpp
  src/rules.h
  src/rules.cpp
  src/rule_b1.cpp
  src/rule_g1.cpp
  src/rule_k1.cpp
  src/rule_k2.cpp
  src/rule_l1.cpp
  src/rule_no_safe_restart.cpp
  src/rule_p1.cpp
  src/rule_p2.cpp
  src/rule_p3.cpp
  src/rule_p4.cpp
  src/rule_p5.cpp
  src/rule_u1.cpp
  src/unit_files.cpp
)
target_include_directories(holonight_packages_advisor
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(holonight_packages_advisor PUBLIC cxx_std_23)
