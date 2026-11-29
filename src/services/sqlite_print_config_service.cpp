#include "app/services/sqlite_print_config_service.hpp"
#include "app/domain/clock.hpp"
#include "raw_drawer_win32.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>

namespace app::services {

namespace {

bool parse_local_timestamp_epoch(const std::string& ts, std::time_t& out_epoch) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (std::sscanf(ts.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) {
        return false;
    }
    std::tm tm_val{};
    tm_val.tm_year = y - 1900;
    tm_val.tm_mon = mo - 1;
    tm_val.tm_mday = d;
    tm_val.tm_hour = h;
    tm_val.tm_min = mi;
    tm_val.tm_sec = s;
    tm_val.tm_isdst = -1;
    const std::time_t t = std::mktime(&tm_val);
    if (t == static_cast<std::time_t>(-1)) {
        return false;
    }
    out_epoch = t;
    return true;
}

} // namespace

SqlitePrintConfigService::SqlitePrintConfigService(
    storage::SqliteDatabase& db,
    std::shared_ptr<contracts::IAccountService> account_service,
    std::string config_dir
) : db_(db), account_service_(std::move(account_service)), config_dir_(std::move(config_dir)) {
    // Valores predeterminados seguros para 80 mm (cajón apagado por omisión)
    config_.profile = contracts::ThermalPaperProfile::Profile80mm;
    config_.printer_name = "";
    config_.nominal_width_mm = 80;
    config_.characters_per_line = 42;
    config_.open_cash_drawer_on_cash = false;
    config_.cash_drawer_pulse_command = contracts::kDefaultCashDrawerPulseCommand;
    load_from_disk();
}

std::filesystem::path SqlitePrintConfigService::get_config_file_path() const {
    std::filesystem::path base;
    if (!config_dir_.empty()) {
        base = std::filesystem::u8path(config_dir_);
    } else {
        const char* env_dir = std::getenv("CAFETERIA_DATA_DIR");
        if (env_dir && *env_dir) {
            base = std::filesystem::u8path(env_dir);
        } else {
            base = std::filesystem::current_path() / "data";
        }
    }
    return base / "station_printer.cfg";
}

void SqlitePrintConfigService::load_from_disk() {
    loaded_ = true;
    auto cfg_path = get_config_file_path();
    if (!std::filesystem::exists(cfg_path)) {
        return;
    }

    std::ifstream f(cfg_path);
    if (!f.is_open()) return;

    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);

        // Trim
        while (!key.empty() && (key.back() == ' ' || key.back() == '\r')) key.pop_back();
        while (!val.empty() && (val.back() == ' ' || val.back() == '\r')) val.pop_back();
        while (!key.empty() && key.front() == ' ') key.erase(key.begin());
        while (!val.empty() && val.front() == ' ') val.erase(val.begin());

        if (key == "profile") {
            if (val == "55mm" || val == "55") {
                config_.profile = contracts::ThermalPaperProfile::Profile55mm;
                config_.nominal_width_mm = 55;
            } else {
                config_.profile = contracts::ThermalPaperProfile::Profile80mm;
                config_.nominal_width_mm = 80;
            }
        } else if (key == "printer_name") {
            if (val == "Impresora Térmica Predeterminada") {
                config_.printer_name = "";
            } else {
                config_.printer_name = val;
            }
        } else if (key == "characters_per_line") {
            try {
                int c = std::stoi(val);
                if (c >= 20 && c <= 80) {
                    config_.characters_per_line = c;
                }
            } catch (...) {}
        } else if (key == "nominal_width_mm") {
            try {
                int w = std::stoi(val);
                if (w == 55 || w == 80) {
                    config_.nominal_width_mm = w;
                }
            } catch (...) {}
        } else if (key == "open_cash_drawer_on_cash") {
            config_.open_cash_drawer_on_cash = (val == "1" || val == "true" || val == "TRUE");
        } else if (key == "cash_drawer_pulse_command") {
            std::vector<std::uint8_t> parsed;
            std::string err;
            if (contracts::parse_cash_drawer_pulse_command(val, parsed, err)) {
                config_.cash_drawer_pulse_command = val;
            }
        }
    }

    // Asegurar consistencia entre perfil y columnas por defecto si no están especificadas
    if (config_.profile == contracts::ThermalPaperProfile::Profile55mm) {
        config_.nominal_width_mm = 55;
        if (config_.characters_per_line > 34) {
            config_.characters_per_line = 28;
        }
    } else {
        config_.nominal_width_mm = 80;
        if (config_.characters_per_line < 36) {
            config_.characters_per_line = 42;
        }
    }
}

bool SqlitePrintConfigService::save_to_disk() {
    auto cfg_path = get_config_file_path();
    std::error_code ec;
    std::filesystem::create_directories(cfg_path.parent_path(), ec);
    if (ec) return false;

    // Escribir en archivo temporal y luego sustituir atómicamente para proteger
    // la configuración anterior ante fallos de escritura, flush o cierre.
    std::filesystem::path tmp_path = cfg_path;
    tmp_path += ".tmp";

    {
        std::ofstream f(tmp_path, std::ios::out | std::ios::trunc);
        if (!f.is_open()) return false;

        f << "profile=" << contracts::to_string(config_.profile) << "\n";
        f << "nominal_width_mm=" << config_.nominal_width_mm << "\n";
        f << "characters_per_line=" << config_.characters_per_line << "\n";
        f << "printer_name=" << config_.printer_name << "\n";
        f << "open_cash_drawer_on_cash=" << (config_.open_cash_drawer_on_cash ? "1" : "0") << "\n";
        f << "cash_drawer_pulse_command=" << config_.cash_drawer_pulse_command << "\n";

        f.flush();
        if (f.fail()) {
            f.close();
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
        f.close();
        if (f.fail()) {
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
    }

    // Sustituir el archivo anterior por el temporal: en caso de fallo se
    // conserva el archivo anterior y la configuración en memoria no se toca.
    std::filesystem::rename(tmp_path, cfg_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
}

contracts::Result<contracts::PrinterStationConfig> SqlitePrintConfigService::get_station_config() {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<contracts::PrinterStationConfig>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    if (!loaded_) {
        load_from_disk();
    }
    return contracts::Result<contracts::PrinterStationConfig>::ok(config_);
}

contracts::OperationResult SqlitePrintConfigService::set_station_config(const contracts::PrinterStationConfig& config) {
    // Comprobación de seguridad en capa de servicios (AGENTS.md):
    // "Ocultar un botón no sustituye una autorización."
    if (!account_service_ || !account_service_->has_permission("config.manage")) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Permiso 'config.manage' requerido para modificar la configuración de impresión de la estación."
        );
    }

    // Validar parámetros
    if (config.nominal_width_mm != 55 && config.nominal_width_mm != 80) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "Ancho nominal no soportado: solo se admiten perfiles térmicos de 55 mm y 80 mm."
        );
    }

    if (config.characters_per_line < 20 || config.characters_per_line > 80) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "Número de caracteres por línea inválido (debe estar entre 20 y 80)."
        );
    }

    std::string pulse_cmd = config.cash_drawer_pulse_command;
    if (pulse_cmd.empty()) {
        pulse_cmd = contracts::kDefaultCashDrawerPulseCommand;
    }
    std::vector<std::uint8_t> parsed_pulse;
    std::string pulse_err;
    if (!contracts::parse_cash_drawer_pulse_command(pulse_cmd, parsed_pulse, pulse_err)) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, pulse_err);
    }

    // Preparar la nueva configuración sin modificar aún la activa en memoria
    contracts::PrinterStationConfig new_config = config;
    new_config.cash_drawer_pulse_command = pulse_cmd;
    if (new_config.profile == contracts::ThermalPaperProfile::Profile55mm) {
        new_config.nominal_width_mm = 55;
    } else {
        new_config.nominal_width_mm = 80;
    }

    // Intercambiar temporalmente config_ para que save_to_disk serialice new_config.
    // Si falla, restaurar el valor anterior para no dejar un estado parcial en memoria.
    contracts::PrinterStationConfig previous_config = config_;
    config_ = new_config;

    if (!save_to_disk()) {
        config_ = previous_config;
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "No se pudo guardar la configuración de impresión en disco. "
            "La configuración activa no fue modificada."
        );
    }

    return contracts::OperationResult::ok();
}

contracts::OperationResult SqlitePrintConfigService::open_cash_drawer(
    contracts::CashDrawerTrigger trigger,
    const std::string& reference_folio
) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Se requiere inicio de sesión para abrir el cajón de dinero."
        );
    }
    if (!loaded_) {
        load_from_disk();
    }

    auto audit_event = [&](const std::string& status, const std::string& reason) {
        std::string details = "motivo=" + std::string(contracts::to_string(trigger));
        if (!reference_folio.empty()) {
            details += ", folio=" + reference_folio;
        }
        details += ", estado=" + status;
        if (!reason.empty()) {
            details += ", detalle=" + reason;
        }
        (void)account_service_->record_audit_event("CASH_DRAWER_OPENED", details);
    };

    if (trigger == contracts::CashDrawerTrigger::Manual) {
        if (!account_service_->has_permission("cash.open_drawer")) {
            const std::string msg = "Permiso 'cash.open_drawer' requerido para abrir manualmente el cajón de dinero.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, msg);
        }
    } else {
        const char* required_perm = (trigger == contracts::CashDrawerTrigger::Sale) ? "pos.sell" : "pos.refund";
        if (!account_service_->has_permission(required_perm)) {
            const std::string msg = std::string("Permiso '") + required_perm + "' requerido para abrir el cajón de dinero.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, msg);
        }
        if (!config_.open_cash_drawer_on_cash) {
            return contracts::OperationResult::ok();
        }
        if (reference_folio.empty()) {
            const std::string msg = "Se requiere el folio de la operación para abrir el cajón de dinero.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, msg);
        }

        auto user_res = account_service_->current_user();
        if (!user_res.is_success()) {
            const std::string msg = "No hay usuario autenticado para validar el turno de caja.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, msg);
        }
        const std::string current_user_id = user_res.value().id;

        // 1. Obtener turno abierto de la sesión actual
        std::string current_open_shift_id;
        {
            auto prep = db_.prepare(
                "SELECT id FROM shifts WHERE cashier_user_id = ? AND is_open = 1 AND closed_at IS NULL LIMIT 1;"
            );
            if (!prep.is_success()) {
                return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
            }
            auto stmt = std::move(prep.value());
            stmt.bind_text(1, current_user_id);
            auto step = stmt.step();
            if (step.is_success() && step.value()) {
                current_open_shift_id = stmt.get_text(0);
            }
        }

        // 2. Validar existencia, método EFECTIVO, turno y antigüedad (< 2 min) en SQLite
        std::string op_shift_id;
        std::string op_created_at;
        std::string op_payment_method;
        bool found = false;

        if (trigger == contracts::CashDrawerTrigger::Sale) {
            auto prep = db_.prepare(
                "SELECT s.shift_id, s.created_at, COALESCE(p.payment_method, '') "
                "FROM sales s "
                "LEFT JOIN payment_records p ON p.sale_id = s.id "
                "WHERE s.folio = ? "
                "LIMIT 1;"
            );
            if (!prep.is_success()) {
                return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
            }
            auto stmt = std::move(prep.value());
            stmt.bind_text(1, reference_folio);
            auto step = stmt.step();
            if (!step.is_success()) {
                return contracts::OperationResult::fail(step.error_code(), step.error_message());
            }
            if (step.value()) {
                found = true;
                op_shift_id = stmt.get_text(0);
                op_created_at = stmt.get_text(1);
                op_payment_method = stmt.get_text(2);
            }
        } else {
            auto prep = db_.prepare(
                "SELECT COALESCE(shift_id, ''), created_at, payment_method "
                "FROM refunds "
                "WHERE folio = ? "
                "LIMIT 1;"
            );
            if (!prep.is_success()) {
                return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
            }
            auto stmt = std::move(prep.value());
            stmt.bind_text(1, reference_folio);
            auto step = stmt.step();
            if (!step.is_success()) {
                return contracts::OperationResult::fail(step.error_code(), step.error_message());
            }
            if (step.value()) {
                found = true;
                op_shift_id = stmt.get_text(0);
                op_created_at = stmt.get_text(1);
                op_payment_method = stmt.get_text(2);
            }
        }

        if (!found) {
            const std::string msg = "El folio indicado no existe en el registro.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, msg);
        }
        if (op_payment_method != "EFECTIVO") {
            const std::string msg = "La operación no corresponde a pago en efectivo (" + op_payment_method + ").";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, msg);
        }
        if (current_open_shift_id.empty() || op_shift_id != current_open_shift_id) {
            const std::string msg = "La operación no pertenece al turno abierto de la sesión actual.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, msg);
        }

        std::time_t op_epoch = 0;
        std::time_t now_epoch = 0;
        const std::string now_local = domain::now().local;
        if (!parse_local_timestamp_epoch(op_created_at, op_epoch) ||
            !parse_local_timestamp_epoch(now_local, now_epoch)) {
            const std::string msg = "No se pudo validar la fecha de confirmación de la operación.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, msg);
        }
        const std::int64_t age_sec = static_cast<std::int64_t>(now_epoch) - static_cast<std::int64_t>(op_epoch);
        if (age_sec >= 120 || age_sec < -60) {
            const std::string msg = "La operación excedió el límite de 2 minutos para apertura automática del cajón.";
            audit_event("rechazado", msg);
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, msg);
        }

        // 3. Garantizar uso único por folio en cash_drawer_openings
        const std::string kind_key = (trigger == contracts::CashDrawerTrigger::Sale) ? "SALE" : "REFUND";
        {
            auto chk = db_.prepare(
                "SELECT 1 FROM cash_drawer_openings WHERE trigger_kind = ? AND reference_folio = ? LIMIT 1;"
            );
            if (!chk.is_success()) {
                return contracts::OperationResult::fail(chk.error_code(), chk.error_message());
            }
            auto stmt = std::move(chk.value());
            stmt.bind_text(1, kind_key);
            stmt.bind_text(2, reference_folio);
            auto step = stmt.step();
            if (step.is_success() && step.value()) {
                const std::string msg = "El cajón de dinero ya fue abierto previamente para el folio " + reference_folio + ".";
                audit_event("rechazado", msg);
                return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, msg);
            }
        }
        {
            auto ins = db_.prepare(
                "INSERT INTO cash_drawer_openings (trigger_kind, reference_folio, opened_at) VALUES (?, ?, ?);"
            );
            if (!ins.is_success()) {
                return contracts::OperationResult::fail(ins.error_code(), ins.error_message());
            }
            auto stmt = std::move(ins.value());
            stmt.bind_text(1, kind_key);
            stmt.bind_text(2, reference_folio);
            stmt.bind_text(3, now_local);
            auto step = stmt.step();
            if (!step.is_success()) {
                const std::string msg = "El cajón de dinero ya fue abierto previamente para el folio " + reference_folio + ".";
                audit_event("rechazado", msg);
                return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, msg);
            }
        }
    }

    // 4. Parsear pulso y enviar RAW
    std::vector<std::uint8_t> pulse_bytes;
    std::string pulse_err;
    if (!contracts::parse_cash_drawer_pulse_command(config_.cash_drawer_pulse_command, pulse_bytes, pulse_err)) {
        audit_event("falló", pulse_err);
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, pulse_err);
    }

    auto send_res = send_raw_cash_drawer_pulse(config_.printer_name, pulse_bytes);
    if (!send_res.is_success()) {
        audit_event("falló", send_res.error_message());
        return send_res;
    }

    audit_event("enviado", "");
    return contracts::OperationResult::ok();
}

} // namespace app::services
