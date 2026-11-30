# Build the app, using the HAL and the sat (tracking) library
#   sattrack     - the final tracker (src/*.c)
#   test/*       - stand-alone hardware tests

option(DEPLOY "scp executables to the board after building" ON)
set(BOARD "beagley@192.168.7.2" CACHE STRING "scp target for DEPLOY")

include_directories(include)

function(deploy target)
  if(DEPLOY)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND "scp" "$<TARGET_FILE:${target}>" "${BOARD}:~"
      COMMENT "Copying ${target} to ${BOARD} HOME directory")
  endif()
endfunction()

# ---- final application ----
file(GLOB MY_SOURCES "src/*.c")
add_executable(sattrack ${MY_SOURCES})
target_include_directories(sattrack PRIVATE src)
target_link_libraries(sattrack LINK_PRIVATE hal sat)
deploy(sattrack)

# ---- tests ----
# Step generator test app
add_executable(stepgen_test test/stepgen_test.c)
target_link_libraries(stepgen_test LINK_PRIVATE hal)

# Rotator manual-control test (joystick -> AZ/EL, encoder + pot readout)
add_executable(rotator_test test/rotator_test.c)
target_link_libraries(rotator_test LINK_PRIVATE hal)
deploy(rotator_test)

# Azimuth encoder unit test + live readout
add_executable(test_azimuth test/test_azimuth.c)
target_link_libraries(test_azimuth LINK_PRIVATE hal)

# GPS module check (NMEA decode on GPS_UART)
add_executable(gps_test test/gps_test.c)
target_link_libraries(gps_test LINK_PRIVATE hal)
deploy(gps_test)
