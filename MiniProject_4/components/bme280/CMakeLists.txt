idf_component_register(SRCS "bme280_sensor.c" "bosch/bme280.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "bosch"
                       REQUIRES i2c_bus
                       PRIV_REQUIRES esp_rom)

# Bosch API: цілочисельна компенсація (без float), тиск у 64-бітному режимі
target_compile_definitions(${COMPONENT_LIB} PRIVATE BME280_64BIT_ENABLE)
