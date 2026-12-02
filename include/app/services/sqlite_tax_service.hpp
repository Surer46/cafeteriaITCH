#ifndef APP_SERVICES_SQLITE_TAX_SERVICE_HPP
#define APP_SERVICES_SQLITE_TAX_SERVICE_HPP

#include <functional>
#include <memory>
#include <string>
#include "app/contracts/account_service.hpp"
#include "app/contracts/tax_service.hpp"
#include "app/storage/sqlite_database.hpp"

namespace app::services {

// Datos fiscales e impuestos del negocio (B22) en SQLite. Cada cambio queda en la bitácora dentro de su transacción.
class SqliteTaxService : public contracts::ITaxService {
public:
    SqliteTaxService(storage::SqliteDatabase& db, std::shared_ptr<contracts::IAccountService> account_service);

    contracts::Result<contracts::FiscalDataDto> get_fiscal_data() override;
    contracts::OperationResult set_fiscal_data(const contracts::FiscalDataDto& data) override;
    contracts::Result<std::vector<contracts::TaxDto>> list_taxes(bool include_inactive = false) override;
    contracts::Result<contracts::TaxDto> create_tax(const std::string& name, std::int64_t rate_bp) override;
    contracts::OperationResult update_tax(const std::string& tax_id, const std::string& name, std::int64_t rate_bp) override;
    contracts::OperationResult set_tax_active(const std::string& tax_id, bool active) override;
    contracts::Result<contracts::TaxUsageDto> get_tax_usage(const std::string& tax_id) override;
    contracts::Result<std::vector<contracts::CategoryTaxDto>> list_category_taxes() override;
    contracts::OperationResult set_category_tax(const std::string& category, const std::string& tax_id) override;
    contracts::Result<contracts::ProductTaxDto> get_product_tax(const std::string& product_id) override;
    contracts::OperationResult set_product_tax(const std::string& product_id, const std::string& tax_id,
                                               const std::string& product_key, const std::string& unit_key) override;
    contracts::Result<contracts::SurchargeTaxDto> get_surcharge_tax() override;
    contracts::OperationResult set_surcharge_tax(const contracts::SurchargeTaxDto& data) override;
    contracts::Result<contracts::PriceTaxMode> get_price_tax_mode() override;
    contracts::Result<contracts::PriceModeExampleDto> preview_price_tax_mode(contracts::PriceTaxMode target) override;
    contracts::OperationResult set_price_tax_mode(contracts::PriceTaxMode mode) override;

private:
    contracts::OperationResult require(const char* permission, const char* message) const;
    // Ejecuta `work` y la bitácora en una transacción; si algo falla no cambia nada.
    contracts::OperationResult write(const char* event, const std::function<contracts::OperationResult(std::string& details)>& work);
    storage::SqliteDatabase& db_;
    std::shared_ptr<contracts::IAccountService> account_service_;
};

} // namespace app::services

#endif // APP_SERVICES_SQLITE_TAX_SERVICE_HPP
