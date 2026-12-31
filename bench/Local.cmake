# A game's frame, to compare releases by (bench_frame.c), the overlap of
# vertices and pixels (bench_overlap.c), and who chooses what is drawn
# (bench_choose.c), on the samples' harness and with containers of the
# conformance suite's folder and some of the samples'.
foreach(bench choose frame overlap)
    add_executable(${PROJECT_NAME}_bench_${bench} bench_${bench}.c
                                                  ${PROJECT_SOURCE_DIR}/samples/harness.c)
    target_link_libraries(${PROJECT_NAME}_bench_${bench} PRIVATE ${PROJECT_NAME})
    target_include_directories(${PROJECT_NAME}_bench_${bench} PRIVATE ${PROJECT_SOURCE_DIR}/samples
                                                                      ${PROJECT_SOURCE_DIR}/test)
    maul_apply_flags(${PROJECT_NAME}_bench_${bench})
endforeach()
# Its views are made with sines and tangents, which these systems keep in a
# library of their own.
if(UNIX AND NOT APPLE)
    target_link_libraries(${PROJECT_NAME}_bench_choose PRIVATE m)
endif()
