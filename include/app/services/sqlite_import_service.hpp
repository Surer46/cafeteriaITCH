#ifndef APP_SERVICES_SQLITE_IMPORT_SERVICE_HPP
#define APP_SERVICES_SQLITE_IMPORT_SERVICE_HPP

#include <memory>
#include "app/contracts/account_service.hpp"
#include "app/contracts/import_service.hpp"
#include "app/services/import_parsing.hpp"
#include "app/services/safety_backup.hpp"
#include "app/storage/sqlite_database.hpp"

namespace app::services {

// B20: importación CSV sobre SQLite. Usa las mismas escrituras que las altas manuales (catalog_writes), todo o nada en
// una sola transacción y, antes de escribir, una copia de seguridad por la interfaz interna ISafetyBackup.
class SqliteImportService : public contracts::IImportService {
public:
    SqliteImportService(storage::SqliteDatabase& db, std::shared_ptr<contracts::IAccountService> account_service,
                        std::shared_ptr<ISafetyBackup> safety_backup);

    contracts::Result<std::string> get_template(contracts::ImportKind kind) override;
    contracts::Result<contracts::ImportPreviewDto> validate_batch(const contracts::ImportBatchDto& batch) override;
    contracts::Result<contracts::ImportResultDto> import_batch(const contracts::ImportBatchDto& batch) override;

private:
    // Añade a los registros ya revisados en formato los motivos que dependen de la base y de los permisos.
    contracts::OperationResult check_against_database(importing::ParsedBatch& parsed);
    bool can(const char* permission) const;

    storage::SqliteDatabase& db_;
    std::shared_ptr<contracts::IAccountService> account_service_;
    std::shared_ptr<ISafetyBackup> safety_backup_;
};

} // namespace app::services

#endif // APP_SERVICES_SQLITE_IMPORT_SERVICE_HPP
