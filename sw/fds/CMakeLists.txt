# SPDX-License-Identifier: Apache-2.0
#
# Copyright (c) 2026 by Francois Retief
# Authors: Francois Retief
#
# CMake build for the OpenDelivery File Delivery Service (fdsd and fdsctl).

cmake_minimum_required(VERSION 3.16)

project(fdsd
    VERSION 0.1.0
    DESCRIPTION "OpenDelivery File Delivery Service"
    LANGUAGES C
)

include(CTest)
include(GNUInstallDirs)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(VARLINK REQUIRED IMPORTED_TARGET libvarlink)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)

# UDP is the only transport that is always compiled. The others are options.
# ZeroMQ needs libzmq. The MQTT transport is the in-tree 3.1.1 client and
# still has a switch, so an image can leave it out. The default for ZeroMQ
# follows whether pkg-config found libzmq. Forcing it on without the library
# is a configure error.
option(FDSD_WITH_TCP "Compile the TCP transport" ON)
option(FDSD_WITH_OPENLINK "Compile the OpenLink transport" ON)
option(FDSD_WITH_MQTT "Compile the MQTT transport" ON)
option(FDSD_WITH_MQUEUE "Compile the POSIX message-queue transport" ON)
pkg_check_modules(ZMQ IMPORTED_TARGET libzmq)
if(NOT DEFINED CACHE{FDSD_WITH_ZMQ})
    if(ZMQ_FOUND)
        set(_fdsd_zmq_default ON)
    else()
        set(_fdsd_zmq_default OFF)
    endif()
else()
    set(_fdsd_zmq_default ${FDSD_WITH_ZMQ})
endif()
option(FDSD_WITH_ZMQ "Compile the ZeroMQ transport (libzmq)" ${_fdsd_zmq_default})
if(FDSD_WITH_ZMQ AND NOT ZMQ_FOUND)
    message(FATAL_ERROR "FDSD_WITH_ZMQ is ON and libzmq was not found")
endif()

# Watch-folder sender. Default off: a ground image that only answers a
# requested put does not need it. The sources arrive in sw/fds/autosend.
# Until that directory is added to this file, ON is refused so the feature
# line cannot claim a watcher that is not linked.
option(FDSD_WITH_AUTOSEND "Compile the watch-folder sender" OFF)
if(FDSD_WITH_AUTOSEND)
    message(FATAL_ERROR
        "FDSD_WITH_AUTOSEND is ON, and sw/fds/autosend is not in this build yet")
endif()

option(FDSD_INSTALL_SYSTEMD "Install systemd service and socket units" ON)
set(FDSD_SYSTEMD_UNITDIR "/etc/systemd/system"
    CACHE PATH "Directory for systemd unit files"
)

# PDU codec. No sockets. The codec unit test links only this library.
add_library(cfdp_codec STATIC
    cfdp/pdu.c
    cfdp/checksum.c
)
target_include_directories(cfdp_codec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(cfdp_codec PRIVATE -Wall -Wextra)

# Filestore, the procedure machines, and the transports selected above.
set(CFDP_TRANSPORT_SOURCES cfdp/transports/udp.c)
set(CFDP_WITH_TCP 0)
set(CFDP_WITH_OPENLINK 0)
set(CFDP_WITH_MQTT 0)
set(CFDP_WITH_ZMQ 0)
set(CFDP_WITH_MQUEUE 0)
set(CFDP_WITH_AUTOSEND 0)
if(FDSD_WITH_TCP)
    list(APPEND CFDP_TRANSPORT_SOURCES cfdp/transports/tcp.c)
    set(CFDP_WITH_TCP 1)
endif()
if(FDSD_WITH_OPENLINK)
    list(APPEND CFDP_TRANSPORT_SOURCES cfdp/transports/openlink.c)
    set(CFDP_WITH_OPENLINK 1)
endif()
if(FDSD_WITH_MQTT)
    list(APPEND CFDP_TRANSPORT_SOURCES cfdp/transports/mqtt.c)
    set(CFDP_WITH_MQTT 1)
endif()
if(FDSD_WITH_ZMQ)
    list(APPEND CFDP_TRANSPORT_SOURCES cfdp/transports/zmq.c)
    set(CFDP_WITH_ZMQ 1)
endif()
if(FDSD_WITH_MQUEUE)
    list(APPEND CFDP_TRANSPORT_SOURCES cfdp/transports/mqueue.c)
    set(CFDP_WITH_MQUEUE 1)
endif()

configure_file(cfdp/features.h.in ${CMAKE_CURRENT_BINARY_DIR}/cfdp/features.h)

add_library(cfdp STATIC
    cfdp/filestore.c
    cfdp/sender1.c
    cfdp/sender2.c
    cfdp/receiver1.c
    cfdp/receiver2.c
    cfdp/persist.c
    cfdp/config.c
    cfdp/userop.c
    cfdp/indicate.c
    cfdp/usermsg.c
    ${CFDP_TRANSPORT_SOURCES}
)
target_include_directories(cfdp PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)
target_link_libraries(cfdp PUBLIC cfdp_codec)
if(FDSD_WITH_ZMQ)
    target_link_libraries(cfdp PUBLIC PkgConfig::ZMQ)
endif()
if(FDSD_WITH_MQUEUE)
    target_link_libraries(cfdp PUBLIC rt)
endif()
target_compile_options(cfdp PRIVATE -Wall -Wextra)

add_executable(fdsd fdsd.c)
target_include_directories(fdsd PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../linux)
target_compile_options(fdsd PRIVATE -Wall -Wextra)
target_link_libraries(fdsd PRIVATE cfdp PkgConfig::VARLINK PkgConfig::SYSTEMD)

add_executable(fdsctl fdsctl.c)
target_include_directories(fdsctl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(fdsctl PRIVATE -Wall -Wextra)
target_link_libraries(fdsctl PRIVATE cfdp PkgConfig::VARLINK)

if(BUILD_TESTING)
    function(fds_add_unit_test name expression)
        cmake_parse_arguments(ARG "" "" "SOURCES;LIBS" ${ARGN})
        add_executable(${name} ${ARG_SOURCES})
        target_compile_options(${name} PRIVATE -Wall -Wextra)
        target_link_libraries(${name} PRIVATE ${ARG_LIBS})
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES
            LABELS unit
            TIMEOUT 30
            PASS_REGULAR_EXPRESSION "${expression}"
        )
    endfunction()

    fds_add_unit_test(cfdp_codec_test "cfdp codec tests passed"
        SOURCES tests/test_codec.c
        LIBS cfdp_codec
    )
    # No socket and no daemon. The list is the two sources below.
    fds_add_unit_test(cfdp_indicate_test "cfdp indication tests passed"
        SOURCES tests/test_indicate.c cfdp/indicate.c
    )
    target_include_directories(cfdp_indicate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    fds_add_unit_test(cfdp_sender_test "cfdp sender tests passed"
        SOURCES tests/test_sender1.c
        LIBS cfdp
    )
    fds_add_unit_test(cfdp_userop_test "cfdp user operation tests passed"
        SOURCES tests/test_userop.c
        LIBS cfdp
    )
    fds_add_unit_test(cfdp_class2_test "cfdp class 2 tests passed"
        SOURCES tests/test_class2.c
        LIBS cfdp
    )
    fds_add_unit_test(cfdp_raise_test "cfdp indication raise tests passed"
        SOURCES tests/test_raise.c
        LIBS cfdp
    )
    fds_add_unit_test(cfdp_usermsg_test "cfdp user message tests passed"
        SOURCES tests/test_usermsg.c
        LIBS cfdp
    )
    fds_add_unit_test(cfdp_tell_test "cfdp user message send tests passed"
        SOURCES tests/test_tell.c
        LIBS cfdp
    )
    fds_add_unit_test(cfdp_receiver_test "cfdp receiver tests passed"
        SOURCES tests/test_receiver1.c
        LIBS cfdp
    )

    # Daemon tests. The argument is the directory that holds fdsd and fdsctl.
    function(fds_add_daemon_test name script expression)
        add_test(
            NAME ${name}
            COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/${script} $<TARGET_FILE_DIR:fdsd>
        )
        set_tests_properties(${name} PROPERTIES
            LABELS integration
            TIMEOUT 60
            PASS_REGULAR_EXPRESSION "${expression}"
        )
    endfunction()

    fds_add_daemon_test(cfdp_class1_send class1_daemon.sh "class 1 send reached finished")
    fds_add_daemon_test(cfdp_class1_receive class1_receive.sh "class 1 receive reached finished")
    fds_add_daemon_test(cfdp_class2_receive class2_daemon.sh "class 2 receive reached finished")
    fds_add_daemon_test(cfdp_list_directory list_directory.sh "list directory returned filestore names")
    fds_add_daemon_test(cfdp_daemon_hardening daemon_hardening.sh "fdsd daemon hardening passed")
    set_tests_properties(cfdp_daemon_hardening PROPERTIES TIMEOUT 90)
    if(FDSD_WITH_OPENLINK)
        fds_add_unit_test(cfdp_openlink_test "cfdp openlink tests passed"
            SOURCES tests/test_openlink.c
            LIBS cfdp
        )
    endif()
    if(FDSD_WITH_TCP)
        fds_add_unit_test(cfdp_tcp_test "cfdp tcp tests passed"
            SOURCES tests/test_tcp.c
            LIBS cfdp
        )
    endif()
    if(FDSD_WITH_MQTT)
        fds_add_unit_test(cfdp_mqtt_test "cfdp mqtt tests passed"
            SOURCES tests/test_mqtt.c
            LIBS cfdp
        )
    endif()
    if(FDSD_WITH_ZMQ)
        fds_add_unit_test(cfdp_zmq_test "cfdp zmq tests passed"
            SOURCES tests/test_zmq.c
            LIBS cfdp
        )
    endif()
    fds_add_unit_test(cfdp_config_test "cfdp config tests passed"
        SOURCES tests/test_config.c
        LIBS cfdp
    )
    fds_add_daemon_test(cfdp_config_peers config_peers.sh "config peers forwarded to entity 9")
    fds_add_daemon_test(cfdp_config_ctl config_ctl.sh "fdsctl config files updated")
    fds_add_unit_test(cfdp_persist_test "cfdp persist tests passed"
        SOURCES tests/test_persist.c
        LIBS cfdp
    )
    fds_add_daemon_test(cfdp_persist_daemon persist_daemon.sh "persisted transfer resumed")
    set_tests_properties(cfdp_persist_daemon PROPERTIES TIMEOUT 90)
    fds_add_unit_test(cfdp_extras_test "cfdp extras tests passed"
        SOURCES tests/test_extras.c
        LIBS cfdp
    )
    if(FDSD_WITH_MQUEUE)
        fds_add_unit_test(cfdp_mqueue_test "cfdp mqueue tests passed"
            SOURCES tests/test_mqueue.c
            LIBS cfdp
        )
    endif()
    add_test(NAME fdsctl_version COMMAND fdsctl version)
    set_tests_properties(fdsctl_version PROPERTIES
        LABELS unit
        TIMEOUT 30
        PASS_REGULAR_EXPRESSION "fdsctl ${PROJECT_VERSION};\\+UDP"
    )
endif()

install(TARGETS fdsd
    RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}
)

install(TARGETS fdsctl
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES org.openspacehdl.fdsd.varlink
    DESTINATION ${CMAKE_INSTALL_DATADIR}/fdsd
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
)

if(FDSD_INSTALL_SYSTEMD)
    install(FILES fdsd.service fdsd.socket
        DESTINATION ${FDSD_SYSTEMD_UNITDIR}
        PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
    )
endif()
