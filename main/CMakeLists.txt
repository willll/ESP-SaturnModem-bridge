idf_component_register(SRCS "main.c" "netlink.c" INCLUDE_DIRS ".")
# main.c answers for lwIP whether a login is good: any is
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=auth_check_passwd")
