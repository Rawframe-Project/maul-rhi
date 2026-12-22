# A game's frame, to compare releases by (bench_frame.c), on the samples'
# harness and with a container of the conformance suite's folder and one
# of the samples'.
add_executable(${PROJECT_NAME}_bench_frame bench_frame.c ${PROJECT_SOURCE_DIR}/samples/harness.c)
target_link_libraries(${PROJECT_NAME}_bench_frame PRIVATE ${PROJECT_NAME})
target_include_directories(${PROJECT_NAME}_bench_frame PRIVATE ${PROJECT_SOURCE_DIR}/samples
                                                               ${PROJECT_SOURCE_DIR}/test)
maul_apply_flags(${PROJECT_NAME}_bench_frame)
