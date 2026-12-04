idf_component_register(SRCS "ui_task.c"
                       INCLUDE_DIRS "include"
                       REQUIRES events
                       PRIV_REQUIRES board esp_driver_gpio esp_driver_ledc)
