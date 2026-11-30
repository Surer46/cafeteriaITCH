#include "app/services/export_writer.hpp"

#include <filesystem>
#include <fstream>
#include "app/services/identifiers.hpp"

namespace app::services::exporting {

using contracts::ErrorCode;
using contracts::OperationResult;

std::string cents_text(std::int64_t cents) {
    const bool neg = cents < 0;
    // |INT64_MIN| no cabe: se opera en unsigned.
    std::uint64_t mag = neg ? static_cast<std::uint64_t>(-(cents + 1)) + 1u : static_cast<std::uint64_t>(cents);
    std::string s = std::to_string(mag / 100) + "." + (mag % 100 < 10 ? "0" : "") + std::to_string(mag % 100);
    return neg ? "-" + s : s;
}

std::string csv_text(const std::string& v) {
    std::string s = v;
    if (!s.empty() && (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' || s[0] == '\t' || s[0] == '\r')) s.insert(s.begin(), '\'');
    bool quote = false;
    for (char c : s) if (c == ',' || c == '"' || c == '\r' || c == '\n') quote = true;
    if (!quote) return s;
    std::string out = "\"";
    for (char c : s) { if (c == '"') out += '"'; out += c; }
    return out + "\"";
}

std::string csv_document(const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows) {
    std::string content = "\xEF\xBB\xBF";
    auto put_line = [&](const std::vector<std::string>& cells) {
        for (std::size_t i = 0; i < cells.size(); ++i) { if (i) content += ','; content += cells[i]; }
        content += "\r\n";
    };
    put_line(header);
    for (const auto& r : rows) put_line(r);
    return content;
}

std::string json_string(const std::string& value) {
    static const char* const kHex = "0123456789abcdef";
    std::string out = "\"";
    for (unsigned char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += kHex[c >> 4];
                    out += kHex[c & 0x0F];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out + "\"";
}

OperationResult write_export_file(const std::string& file_path, const std::string& content, bool overwrite, std::string& file_name) {
    namespace fs = std::filesystem;
    if (file_path.empty()) return OperationResult::fail(ErrorCode::InvalidInput, "Elige dónde guardar el archivo");
    const fs::path target = fs::u8path(file_path);
    file_name = target.filename().u8string();
    if (file_name.empty() || file_name == "." || file_name == "..")
        return OperationResult::fail(ErrorCode::InvalidInput, "Elige un nombre de archivo");
    std::error_code ec;
    const fs::path dir = target.has_parent_path() ? target.parent_path() : fs::path(".");
    if (!fs::is_directory(dir, ec))
        return OperationResult::fail(ErrorCode::InvalidInput, "No se encontró la carpeta o la USB. Revisa que esté conectada y elige otra ubicación.");
    if (fs::is_directory(target, ec))
        return OperationResult::fail(ErrorCode::InvalidInput, "Elige un nombre de archivo, no una carpeta");
    if (fs::exists(target, ec) && !overwrite)
        return OperationResult::fail(ErrorCode::Conflict, "Ya existe un archivo con ese nombre. Elige otro nombre o confirma que quieres reemplazarlo.");

    const char* kWriteError = "No se pudo guardar el archivo. Revisa que la carpeta o la USB tenga espacio y permiso para escribir.";
    const fs::path tmp = dir / fs::u8path(file_name + ".parcial-" + generate_id("csv").substr(0, 12));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return OperationResult::fail(ErrorCode::StorageFailure, kWriteError);
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out) { out.close(); fs::remove(tmp, ec); return OperationResult::fail(ErrorCode::StorageFailure, kWriteError); }
    }
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code ec2;
        fs::remove(tmp, ec2);
        return OperationResult::fail(ErrorCode::StorageFailure, kWriteError);
    }
    return OperationResult::ok();
}

} // namespace app::services::exporting
