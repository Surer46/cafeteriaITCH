#ifndef APP_CONTRACTS_PRINT_CONFIG_SERVICE_HPP
#define APP_CONTRACTS_PRINT_CONFIG_SERVICE_HPP

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>
#include "app/contracts/result.hpp"

namespace app::contracts {

constexpr const char* kDefaultCashDrawerPulseCommand = "27 112 0 25 250";

enum class CashDrawerTrigger {
    Sale,
    Refund,
    Manual
};

inline const char* to_string(CashDrawerTrigger trigger) {
    switch (trigger) {
        case CashDrawerTrigger::Sale: return "venta";
        case CashDrawerTrigger::Refund: return "reembolso";
        case CashDrawerTrigger::Manual: return "manual";
        default: return "manual";
    }
}

/// Parsea y valida un comando de pulso ESC/POS expresado en bytes decimales (0..255) o hexadecimales (0x00..0xFF),
/// separados por espacios o comas. Exige entre 1 y 32 bytes.
inline bool parse_cash_drawer_pulse_command(
    const std::string& command,
    std::vector<std::uint8_t>& out_bytes,
    std::string& out_error
) {
    out_bytes.clear();
    out_error.clear();

    std::string normalized = command;
    for (char& ch : normalized) {
        if (ch == ',' || ch == ';' || ch == '\t' || ch == '\r' || ch == '\n') {
            ch = ' ';
        }
    }

    std::istringstream iss(normalized);
    std::string token;
    while (iss >> token) {
        if (out_bytes.size() >= 32) {
            out_bytes.clear();
            out_error = "El pulso del cajón de dinero no puede exceder 32 bytes.";
            return false;
        }
        try {
            std::size_t pos = 0;
            int base = 10;
            if (token.size() > 2 && token[0] == '0' && (token[1] == 'x' || token[1] == 'X')) {
                base = 16;
            }
            const long val = std::stol(token, &pos, base);
            if (pos != token.size() || val < 0 || val > 255) {
                out_bytes.clear();
                out_error = "Byte inválido en el pulso del cajón de dinero: '" + token + "' (use enteros 0-255 o hex 0x00-0xFF).";
                return false;
            }
            out_bytes.push_back(static_cast<std::uint8_t>(val));
        } catch (...) {
            out_bytes.clear();
            out_error = "Byte inválido en el pulso del cajón de dinero: '" + token + "'.";
            return false;
        }
    }

    if (out_bytes.empty()) {
        out_error = "El pulso del cajón de dinero debe contener entre 1 y 32 bytes (por omisión: 27 112 0 25 250).";
        return false;
    }
    return true;
}

enum class ThermalPaperProfile {
    Profile80mm, // 80 mm nominal (~72 mm útil en DC, 40-48 columnas monoespaciadas)
    Profile55mm  // 55 mm nominal (~48 mm útil en DC, 24-30 columnas monoespaciadas)
};

inline const char* to_string(ThermalPaperProfile profile) {
    switch (profile) {
        case ThermalPaperProfile::Profile80mm: return "80mm";
        case ThermalPaperProfile::Profile55mm: return "55mm";
        default: return "80mm";
    }
}

inline ThermalPaperProfile profile_from_string(const std::string& str) {
    if (str == "55mm" || str == "55") {
        return ThermalPaperProfile::Profile55mm;
    }
    return ThermalPaperProfile::Profile80mm;
}

struct PrinterStationConfig {
    ThermalPaperProfile profile{ThermalPaperProfile::Profile80mm};
    std::string printer_name{""}; // Cadena vacía = impresora predeterminada del sistema
    int nominal_width_mm{80};    // 80 o 55 mm
    int characters_per_line{42}; // Ancho de columna en texto monoespaciado
    bool open_cash_drawer_on_cash{false}; // T20: apagado por omisión
    std::string cash_drawer_pulse_command{kDefaultCashDrawerPulseCommand}; // ESC p 0 25 250
};

class IPrintConfigService {
public:
    virtual ~IPrintConfigService() = default;

    virtual Result<PrinterStationConfig> get_station_config() = 0;
    virtual OperationResult set_station_config(const PrinterStationConfig& config) = 0;
    // T20: abre el cajón de dinero mediante pulso RAW ESC/POS y registra CASH_DRAWER_OPENED en bitácora.
    // Para Sale/Refund valida en el servicio: folio existente, pago en efectivo, turno abierto del usuario actual,
    // confirmación menor a 2 minutos y uso único por folio. Para Manual exige permiso cash.open_drawer.
    virtual OperationResult open_cash_drawer(
        CashDrawerTrigger trigger,
        const std::string& reference_folio = ""
    ) = 0;
};

} // namespace app::contracts

#endif // APP_CONTRACTS_PRINT_CONFIG_SERVICE_HPP
