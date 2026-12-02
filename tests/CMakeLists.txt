cmake_minimum_required(VERSION 3.16)

# Copiar migraciones al directorio de binarios de pruebas para ejecución aislada
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/../migrations" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/../migrations" DESTINATION "${CMAKE_BINARY_DIR}")

add_custom_target(copy_migrations ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/../migrations"
        "${CMAKE_CURRENT_BINARY_DIR}/migrations"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/../migrations"
        "${CMAKE_BINARY_DIR}/migrations"
)

# Test de contratos, dominio y hashing
add_executable(test_contracts
    test_contracts.cpp
)
target_link_libraries(test_contracts PRIVATE
    app_contracts
    app_domain
    app_crypto
)
add_test(NAME ContractsTest COMMAND test_contracts)

# Test de almacenamiento SQLite, persistencia y seguridad
add_executable(test_storage
    test_storage.cpp
)
target_link_libraries(test_storage PRIVATE
    app_storage
    app_services
    app_contracts
    app_crypto
    sqlite3
)
add_dependencies(test_storage copy_migrations)
target_compile_definitions(test_storage PRIVATE
    MIGRATIONS_DIR_PATH="${CMAKE_CURRENT_BINARY_DIR}/migrations"
    SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations"
    MIGRATIONS_FILE_PATH="${CMAKE_CURRENT_BINARY_DIR}/migrations/001_initial_schema.sql"
    SOURCE_MIGRATIONS_PATH="${CMAKE_SOURCE_DIR}/migrations/001_initial_schema.sql"
)
add_test(NAME StorageTest COMMAND test_storage)

# Test B1/I5: respaldo local seguro y restauración
add_executable(test_backup
    test_backup.cpp
)
target_link_libraries(test_backup PRIVATE
    app_storage
    app_services
    app_contracts
    app_crypto
    sqlite3
)
add_dependencies(test_backup copy_migrations)
target_compile_definitions(test_backup PRIVATE
    MIGRATIONS_DIR_PATH="${CMAKE_CURRENT_BINARY_DIR}/migrations"
    SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations"
)
add_test(NAME BackupTest COMMAND test_backup)

# Test B2: servicio de reportes (resumen diario)
add_executable(test_reports
    test_reports.cpp
)
target_link_libraries(test_reports PRIVATE
    app_storage
    app_services
    app_contracts
    app_crypto
    sqlite3
)
add_dependencies(test_reports copy_migrations)
target_compile_definitions(test_reports PRIVATE
    MIGRATIONS_DIR_PATH="${CMAKE_CURRENT_BINARY_DIR}/migrations"
    SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations"
)
add_test(NAME ReportsTest COMMAND test_reports)

# Test B15: corte de turno, cerrar el turno de otro, movimientos de caja, reportes por rango y CSV
add_executable(test_b15
    test_b15.cpp
)
target_link_libraries(test_b15 PRIVATE
    app_storage
    app_services
    app_contracts
    app_crypto
    sqlite3
)
add_dependencies(test_b15 copy_migrations)
target_compile_definitions(test_b15 PRIVATE
    MIGRATIONS_DIR_PATH="${CMAKE_CURRENT_BINARY_DIR}/migrations"
    SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations"
)
add_test(NAME ShiftCloseoutTest COMMAND test_b15 shift)
add_test(NAME ReportsRangeTest COMMAND test_b15 reports)

# Test B18: reembolsos de ventas y cargo extra por pago con tarjeta
add_executable(test_b18 test_b18.cpp)
target_link_libraries(test_b18 PRIVATE app_services app_storage app_contracts app_crypto sqlite3)
target_compile_definitions(test_b18 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME RefundTest COMMAND test_b18 refund)
add_test(NAME CardSurchargeTest COMMAND test_b18 surcharge)
set_tests_properties(RefundTest CardSurchargeTest PROPERTIES TIMEOUT 300)

add_executable(test_b19 test_b19.cpp)
target_link_libraries(test_b19 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b19 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME UnitFormatTest COMMAND test_b19 units)
add_test(NAME ShoppingListTextTest COMMAND test_b19 text)
add_test(NAME ShoppingListTest COMMAND test_b19 shopping)
set_tests_properties(UnitFormatTest ShoppingListTextTest ShoppingListTest PROPERTIES TIMEOUT 300)

add_executable(test_b20 test_b20.cpp)
target_link_libraries(test_b20 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b20 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME CsvReaderTest COMMAND test_b20 csv)
add_test(NAME QuantityParseTest COMMAND test_b20 quantity)
add_test(NAME ImportTest COMMAND test_b20 import)
add_test(NAME ImportTaxTest COMMAND test_b20 taxes)   # B23
set_tests_properties(CsvReaderTest QuantityParseTest ImportTest ImportTaxTest PROPERTIES TIMEOUT 300)

add_executable(test_b21 test_b21.cpp)
target_link_libraries(test_b21 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b21 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME ManualDiscountDomainTest COMMAND test_b21 domain)
add_test(NAME ManualDiscountAuthTest COMMAND test_b21 auth)
add_test(NAME ManualDiscountSaleTest COMMAND test_b21 sale)
set_tests_properties(ManualDiscountDomainTest ManualDiscountAuthTest ManualDiscountSaleTest PROPERTIES TIMEOUT 300)

add_executable(test_b22 test_b22.cpp)
target_link_libraries(test_b22 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b22 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME TaxDomainTest COMMAND test_b22 domain)
add_test(NAME TaxConfigTest COMMAND test_b22 config)
add_test(NAME TaxSaleTest COMMAND test_b22 sale)
add_test(NAME InvoiceExportTest COMMAND test_b22 export)
add_test(NAME TaxMigrationTest COMMAND test_b22 migration)
set_tests_properties(TaxDomainTest TaxConfigTest TaxSaleTest InvoiceExportTest TaxMigrationTest PROPERTIES TIMEOUT 300)

# Test B24: datos del cliente que pide la factura (receptor)
add_executable(test_b24 test_b24.cpp)
target_link_libraries(test_b24 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b24 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME ReceiverTest COMMAND test_b24 receiver)
add_test(NAME ReceiverExportTest COMMAND test_b24 export)
add_test(NAME ReceiverMigrationTest COMMAND test_b24 migration)
set_tests_properties(ReceiverTest ReceiverExportTest ReceiverMigrationTest PROPERTIES TIMEOUT 300)

# Test B25: precios con impuesto agregado
add_executable(test_b25 test_b25.cpp)
target_link_libraries(test_b25 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b25 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME AddedTaxDomainTest COMMAND test_b25 domain)
add_test(NAME PriceModeTest COMMAND test_b25 mode)
add_test(NAME AddedTaxSaleTest COMMAND test_b25 sale)
add_test(NAME AddedTaxFlowsTest COMMAND test_b25 flows)
add_test(NAME AddedTaxMigrationTest COMMAND test_b25 migration)
add_test(NAME AddedTaxGoldenTest COMMAND test_b25 ticket)
set_tests_properties(AddedTaxDomainTest PriceModeTest AddedTaxSaleTest AddedTaxFlowsTest AddedTaxMigrationTest AddedTaxGoldenTest PROPERTIES TIMEOUT 300)

# Test B26: etiqueta + imp. por producto
add_executable(test_b26 test_b26.cpp)
target_link_libraries(test_b26 PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
target_compile_definitions(test_b26 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME TaxLabelFieldsTest COMMAND test_b26 fields)
add_test(NAME TaxLabelImportTest COMMAND test_b26 import)
set_tests_properties(TaxLabelFieldsTest TaxLabelImportTest PROPERTIES TIMEOUT 300)

# Test T20: configuración del cajón de dinero, permiso cash.open_drawer y validación/bitácora en servicio
add_executable(test_t20_drawer_service test_t20_drawer_service.cpp)
target_link_libraries(test_t20_drawer_service PRIVATE app_services app_storage app_contracts app_domain app_crypto sqlite3)
add_dependencies(test_t20_drawer_service copy_migrations)
target_compile_definitions(test_t20_drawer_service PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME DrawerServiceTest COMMAND test_t20_drawer_service)
set_tests_properties(DrawerServiceTest PROPERTIES TIMEOUT 300)

# Ejecutable aislado de integración para reintento real de idempotencia a nivel de servicio
add_executable(test_idempotency_runner
    test_idempotency_runner.cpp
)
target_link_libraries(test_idempotency_runner PRIVATE
    app_storage
    app_services
    app_contracts
    app_crypto
    sqlite3
)
add_dependencies(test_idempotency_runner copy_migrations)

# Test de diseño, paginación y renderizado de tickets con wxWidgets
if(wxWidgets_FOUND)
    add_executable(test_ticket_printing
        test_ticket_printing.cpp
        ../src/frontend/ticket_layout.cpp
        ../src/frontend/app.rc
    )
    # app.rc incluye el recurso de version generado por el CMakeLists raiz.
    target_include_directories(test_ticket_printing PRIVATE ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(test_ticket_printing PRIVATE
        app_contracts
        ${wxWidgets_LIBRARIES}
    )
    if(MINGW)
        target_link_options(test_ticket_printing PRIVATE "-specs=${CMAKE_SOURCE_DIR}/cmake/no-default-manifest.specs")
    endif()
    add_test(NAME TicketPrintingTest COMMAND test_ticket_printing)
endif()

# Configurar entorno de CTest para reproducibilidad total en Windows sin preparar PATH manualmente
if(WIN32)
    if(CMAKE_CXX_COMPILER)
        get_filename_component(COMPILER_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    endif()
    if(wxWidgets_LIB_DIR)
        file(GLOB WX_TEST_DLLS "${wxWidgets_LIB_DIR}/*.dll")
        if(WX_TEST_DLLS)
            file(COPY ${WX_TEST_DLLS} DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
        endif()
    endif()
    set_tests_properties(ContractsTest StorageTest BackupTest ReportsTest ShiftCloseoutTest ReportsRangeTest PROPERTIES
        ENVIRONMENT "PATH=${CMAKE_CURRENT_BINARY_DIR};${CMAKE_BINARY_DIR};${wxWidgets_LIB_DIR};${COMPILER_BIN_DIR};$ENV{PATH}"
    )
    if(wxWidgets_FOUND)
        set_tests_properties(TicketPrintingTest PROPERTIES
            ENVIRONMENT "PATH=${CMAKE_CURRENT_BINARY_DIR};${CMAKE_BINARY_DIR};${wxWidgets_LIB_DIR};${COMPILER_BIN_DIR};$ENV{PATH}"
        )
    endif()
endif()


# Test B7: decisión de la carpeta de datos (función pura, sin wxWidgets)
add_executable(test_data_dir_policy
    test_data_dir_policy.cpp
)
target_link_libraries(test_data_dir_policy PRIVATE
    app_services
)
add_test(NAME DataDirPolicyTest COMMAND test_data_dir_policy)

# Test B7: paquete (cmake --install en un prefijo temporal) y autocomprobación del ejecutable instalado.
# Solo tiene sentido en Release con app_desktop; en otro caso la prueba termina con 77 (OMITIDA en CTest).
if(WIN32)
    add_executable(test_package
        test_package.cpp
    )
    set(PACKAGE_TEST_ENABLED 0)
    if(TARGET app_desktop AND CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CAFETERIA_TEST_HOOKS)
        set(PACKAGE_TEST_ENABLED 1)
        add_dependencies(test_package app_desktop copy_migrations)
    endif()
    target_compile_definitions(test_package PRIVATE
        PACKAGE_TEST_ENABLED=${PACKAGE_TEST_ENABLED}
        CMAKE_COMMAND_PATH="${CMAKE_COMMAND}"
        BUILD_DIR_PATH="${CMAKE_BINARY_DIR}"
        SOURCE_DIR_PATH="${CMAKE_SOURCE_DIR}"
        OBJDUMP_PATH="${CMAKE_OBJDUMP}"
        SYSTEM_DLLS_FILE_PATH="${CMAKE_SOURCE_DIR}/cmake/windows_system_dlls.txt"
        PACKAGE_VERSION="${PROJECT_VERSION}"
    )
    target_link_libraries(test_package PRIVATE version)
    add_test(NAME PackageTest COMMAND test_package)
    set_tests_properties(PackageTest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
endif()

# Tests B8: arranque seguro (respaldo previo, integridad), límite de intentos de inicio de sesión
# y autorización en todos los servicios reales.
foreach(b8_test test_startup test_login_lockout test_authorization test_startup_timing test_sha256 test_hash_memory)
    add_executable(${b8_test} ${b8_test}.cpp)
    target_link_libraries(${b8_test} PRIVATE
        app_services
        app_storage
        app_contracts
        app_crypto
        sqlite3
    )
    target_compile_definitions(${b8_test} PRIVATE
        SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations"
    )
endforeach()
add_test(NAME StartupTest COMMAND test_startup)
add_test(NAME LoginLockoutTest COMMAND test_login_lockout)
add_test(NAME AuthorizationTest COMMAND test_authorization)
add_test(NAME StartupTimingSmokeTest COMMAND test_startup_timing 1500)

target_link_libraries(test_hash_memory PRIVATE psapi)
add_test(NAME Sha256Test COMMAND test_sha256)
add_test(NAME HashMemorySmokeTest COMMAND test_hash_memory)

# Test B10: compila el instalador de Windows (Inno Setup) sin instalarlo. Solo Release con ISCC.exe disponible;
# si no, termina con 77 (OMITIDA).
if(WIN32)
    add_executable(test_installer test_installer.cpp)
    set(INSTALLER_TEST_ENABLED 0)
    if(TARGET app_desktop AND CAFETERIA_ISCC AND CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CAFETERIA_TEST_HOOKS)
        set(INSTALLER_TEST_ENABLED 1)
        add_dependencies(test_installer app_desktop)
    endif()
    target_compile_definitions(test_installer PRIVATE
        INSTALLER_TEST_ENABLED=${INSTALLER_TEST_ENABLED}
        CMAKE_COMMAND_PATH="${CMAKE_COMMAND}"
        BUILD_DIR_PATH="${CMAKE_BINARY_DIR}"
        ISCC_PATH="${CAFETERIA_ISCC}"
        ISS_PATH="${CMAKE_SOURCE_DIR}/packaging/cafeteria.iss"
        SCRIPT_PATH="${CMAKE_SOURCE_DIR}/cmake/build_installer.cmake"
        PACKAGE_VERSION="${PROJECT_VERSION}"
    )
    target_link_libraries(test_installer PRIVATE version)
    add_test(NAME InstallerTest COMMAND test_installer)
    set_tests_properties(InstallerTest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
endif()

# Tests B12: respaldo automático al cerrar turno y cierre por Windows (WM_ENDSESSION) del ejecutable real.
add_executable(test_auto_backup test_auto_backup.cpp)
target_link_libraries(test_auto_backup PRIVATE app_services app_storage app_contracts app_crypto sqlite3)
target_compile_definitions(test_auto_backup PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME AutoBackupTest COMMAND test_auto_backup)
set_tests_properties(AutoBackupTest PROPERTIES TIMEOUT 900)

# Tests B14: promociones, combos, existencia de productos directos y descuentos.
add_executable(test_promotions test_promotions.cpp)
target_link_libraries(test_promotions PRIVATE app_services app_storage app_contracts app_crypto sqlite3)
target_compile_definitions(test_promotions PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME PromotionsTest COMMAND test_promotions)
set_tests_properties(PromotionsTest PROPERTIES TIMEOUT 600)

# Tests B16: estado de existencia y último movimiento de los productos.
add_executable(test_b16 test_b16.cpp)
target_link_libraries(test_b16 PRIVATE app_services app_storage app_contracts app_crypto sqlite3)
target_compile_definitions(test_b16 PRIVATE SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
add_test(NAME ProductStockStatusTest COMMAND test_b16)
set_tests_properties(ProductStockStatusTest PROPERTIES TIMEOUT 300)

# Tests B11: actualizaciones (cliente HTTP falso + criptografía CNG real; sin red).
if(WIN32)
    add_executable(test_update test_update.cpp)
    target_link_libraries(test_update PRIVATE app_services app_storage app_contracts app_crypto sqlite3)
    target_compile_definitions(test_update PRIVATE
        SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations"
        TOOLS_DIR="${CMAKE_SOURCE_DIR}/tools"
        TEST_PRIVATE_KEY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/update_test_key.priv"
        TEST_PUBLIC_KEY_HEX="a6660f9e6acff5026f620d6d83244fe3eb7eb19ed4c1e6a9061371d697d736b66e2e12e6e170ac9eb6e3d31ab113fc891eb3a6aadf3f8f413e0e9e069b4bdfea")
    add_test(NAME UpdateTest COMMAND test_update)
    set_tests_properties(UpdateTest PROPERTIES TIMEOUT 900)
endif()

if(WIN32)
    add_executable(test_endsession test_endsession.cpp)
    target_link_libraries(test_endsession PRIVATE app_services app_storage app_contracts app_crypto sqlite3)
    set(ENDSESSION_TEST_ENABLED 0)
    if(TARGET app_desktop AND CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CAFETERIA_TEST_HOOKS)
        set(ENDSESSION_TEST_ENABLED 1)
        add_dependencies(test_endsession app_desktop)
        target_compile_definitions(test_endsession PRIVATE APP_EXE_PATH="$<TARGET_FILE:app_desktop>")
    else()
        target_compile_definitions(test_endsession PRIVATE APP_EXE_PATH="")
    endif()
    target_compile_definitions(test_endsession PRIVATE
        ENDSESSION_TEST_ENABLED=${ENDSESSION_TEST_ENABLED}
        SOURCE_MIGRATIONS_DIR="${CMAKE_SOURCE_DIR}/migrations")
    add_test(NAME EndSessionTest COMMAND test_endsession)
    set_tests_properties(EndSessionTest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
endif()
