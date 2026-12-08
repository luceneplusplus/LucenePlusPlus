project(concurrentsearch)

add_executable(concurrentsearch main.cpp)

target_include_directories(concurrentsearch
  PRIVATE
    $<BUILD_INTERFACE:${lucene++_BINARY_DIR}/include>
    $<BUILD_INTERFACE:${lucene++_SOURCE_DIR}/include/lucene++>
    ${Boost_INCLUDE_DIRS})

target_link_libraries(concurrentsearch
  PRIVATE
    Boost::boost
    Boost::filesystem
    lucene++::lucene++)
