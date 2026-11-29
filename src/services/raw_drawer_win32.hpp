#ifndef APP_SERVICES_RAW_DRAWER_WIN32_HPP
#define APP_SERVICES_RAW_DRAWER_WIN32_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/result.hpp"

namespace app::services {

/// Envía una secuencia de bytes RAW (p. ej. pulso ESC/POS del cajón de dinero) a la impresora configurada
/// mediante el spooler de Windows (OpenPrinterW / StartDocPrinterW con tipo "RAW" / WritePrinter / ClosePrinter).
/// En compilaciones con CAFETERIA_TEST_HOOKS permite redirigir los bytes a CAFETERIA_TEST_DRAWER_OUT o simular fallo
/// con CAFETERIA_TEST_DRAWER_FAIL=1 sin requerir hardware físico.
contracts::OperationResult send_raw_cash_drawer_pulse(
    const std::string& printer_name_utf8,
    const std::vector<std::uint8_t>& pulse_bytes
);

} // namespace app::services

#endif // APP_SERVICES_RAW_DRAWER_WIN32_HPP
