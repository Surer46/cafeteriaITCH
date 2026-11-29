#include "raw_drawer_win32.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <winspool.h>
#endif

namespace app::services {

namespace {

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<std::size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return out;
}

std::wstring get_default_printer_wide() {
    DWORD needed = 0;
    GetDefaultPrinterW(nullptr, &needed);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    if (!GetDefaultPrinterW(buf.data(), &needed)) return {};
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return buf;
}

struct RawPrinterGuard {
    HANDLE handle{nullptr};
    bool doc_started{false};
    bool page_started{false};

    ~RawPrinterGuard() {
        if (page_started && handle) EndPagePrinter(handle);
        if (doc_started && handle) EndDocPrinter(handle);
        if (handle) ClosePrinter(handle);
    }
};
#endif

} // namespace

contracts::OperationResult send_raw_cash_drawer_pulse(
    const std::string& printer_name_utf8,
    const std::vector<std::uint8_t>& pulse_bytes
) {
    if (pulse_bytes.empty() || pulse_bytes.size() > 32) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "Secuencia de pulso del cajón de dinero inválida (debe tener entre 1 y 32 bytes)."
        );
    }

#ifdef CAFETERIA_TEST_HOOKS
    const char* sim_fail = std::getenv("CAFETERIA_TEST_DRAWER_FAIL");
    if (sim_fail && std::string(sim_fail) == "1") {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "Fallo simulado al enviar el pulso al cajón de dinero."
        );
    }
    const char* out_path = std::getenv("CAFETERIA_TEST_DRAWER_OUT");
    if (out_path && *out_path) {
        const std::filesystem::path target = std::filesystem::u8path(out_path);
        std::error_code ec;
        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path(), ec);
        }
        std::ofstream f(target, std::ios::binary | std::ios::app);
        if (!f.is_open()) {
            return contracts::OperationResult::fail(
                contracts::ErrorCode::StorageFailure,
                "No se pudo abrir el archivo de salida del gancho de cajón de dinero."
            );
        }
        f.write(reinterpret_cast<const char*>(pulse_bytes.data()),
                static_cast<std::streamsize>(pulse_bytes.size()));
        f.flush();
        if (f.fail()) {
            return contracts::OperationResult::fail(
                contracts::ErrorCode::StorageFailure,
                "No se pudieron escribir los bytes del pulso del cajón de dinero."
            );
        }
        return contracts::OperationResult::ok();
    }
#endif

#ifdef _WIN32
    std::wstring target_printer = printer_name_utf8.empty()
        ? get_default_printer_wide()
        : utf8_to_wide(printer_name_utf8);
    if (target_printer.empty()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "No hay una impresora térmica configurada ni predeterminada para abrir el cajón de dinero."
        );
    }

    RawPrinterGuard guard;
    if (!OpenPrinterW(target_printer.data(), &guard.handle, nullptr) || !guard.handle) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "No se pudo abrir la impresora configurada para enviar el pulso del cajón de dinero."
        );
    }

    wchar_t doc_name[] = L"Cafeteria ITCH - Apertura de cajon";
    wchar_t data_type[] = L"RAW";
    DOC_INFO_1W doc_info{};
    doc_info.pDocName = doc_name;
    doc_info.pOutputFile = nullptr;
    doc_info.pDatatype = data_type;

    if (StartDocPrinterW(guard.handle, 1, reinterpret_cast<LPBYTE>(&doc_info)) == 0) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "No se pudo iniciar el trabajo RAW en la impresora para abrir el cajón de dinero."
        );
    }
    guard.doc_started = true;

    if (!StartPagePrinter(guard.handle)) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "No se pudo iniciar la página RAW para abrir el cajón de dinero."
        );
    }
    guard.page_started = true;

    DWORD written = 0;
    if (!WritePrinter(
            guard.handle,
            const_cast<std::uint8_t*>(pulse_bytes.data()),
            static_cast<DWORD>(pulse_bytes.size()),
            &written) ||
        written != static_cast<DWORD>(pulse_bytes.size())) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::StorageFailure,
            "No se completó el envío del pulso RAW al cajón de dinero."
        );
    }

    return contracts::OperationResult::ok();
#else
    (void)printer_name_utf8;
    return contracts::OperationResult::fail(
        contracts::ErrorCode::StorageFailure,
        "El envío RAW al cajón de dinero solo está soportado en Windows."
    );
#endif
}

} // namespace app::services
