# Windows 11 fix for TinyUSB's NCM driver (include after pico_sdk_init()).
#
# Since the September 2026 update (KB5124008), Windows' usbncm.sys requires
# wNdbInDivisor / wNdbOutDivisor in the NTB parameters to be >= 4 and a power of 2.
# The TinyUSB bundled with Pico SDK 2.2.0 hardcodes both to 1, so Windows stops the
# adapter with Code 10 (STATUS_DEVICE_HARDWARE_ERROR).
# Upstream fix: hathach/tinyusb#3914 (not in the SDK yet: raspberrypi/pico-sdk#3305).
#
# The SDK is shared with other projects, so it is left untouched: this build compiles a
# copy of ncm_device.c with both divisors set to 4. Once the SDK's TinyUSB ships the fix
# the copy is identical to the original and this file can be removed.

get_target_property(_tusb_sources tinyusb_device_base INTERFACE_SOURCES)
list(FILTER _tusb_sources INCLUDE REGEX "/class/net/ncm_device\\.c$")
list(LENGTH _tusb_sources _count)
if(NOT _count EQUAL 1)
    message(FATAL_ERROR "tinyusb_ncm_fix: ncm_device.c not found in tinyusb_device_base")
endif()
list(GET _tusb_sources 0 _ncm_orig)

file(READ "${_ncm_orig}" _src)
string(REGEX REPLACE "(\\.wNdb(In|Out)Divisor[ \t]*=[ \t]*)1," "\\14," _src "${_src}")
string(REGEX MATCHALL "\\.wNdb(In|Out)Divisor[ \t]*=[ \t]*4," _fixed "${_src}")
list(LENGTH _fixed _count)
if(NOT _count EQUAL 2)
    message(FATAL_ERROR "tinyusb_ncm_fix: could not set wNdbIn/OutDivisor in ${_ncm_orig}; check the TinyUSB version")
endif()

# configure_file only rewrites the copy when its content changes (no needless rebuilds)
set(_ncm_fixed "${CMAKE_BINARY_DIR}/tinyusb_ncm_fix/ncm_device.c")
file(WRITE "${_ncm_fixed}.in" "${_src}")
configure_file("${_ncm_fixed}.in" "${_ncm_fixed}" COPYONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ncm_orig}")

get_target_property(_tusb_sources tinyusb_device_base INTERFACE_SOURCES)
list(TRANSFORM _tusb_sources REPLACE "^.*/class/net/ncm_device\\.c$" "${_ncm_fixed}")
set_property(TARGET tinyusb_device_base PROPERTY INTERFACE_SOURCES "${_tusb_sources}")

# the copy includes "ncm.h" / "net_device.h", which sit next to the original
get_filename_component(TINYUSB_NCM_DIR "${_ncm_orig}" DIRECTORY)
