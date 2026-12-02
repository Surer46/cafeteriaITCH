#ifndef APP_SERVICES_SQLITE_CART_SERVICE_HPP
#define APP_SERVICES_SQLITE_CART_SERVICE_HPP

#include <memory>
#include <string>
#include "app/contracts/cart_service.hpp"
#include "app/services/authorization.hpp"
#include "app/contracts/account_service.hpp"
#include "app/contracts/catalog_service.hpp"
#include "app/services/promotion_engine.hpp"
#include "app/storage/sqlite_database.hpp"

namespace app::services {

class SqliteCartService : public contracts::ICartService {
public:
    SqliteCartService(
        storage::SqliteDatabase& db,
        std::shared_ptr<contracts::IAccountService> account_service,
        std::shared_ptr<contracts::ICatalogService> catalog_service,
        LocalClock clock = {}   // hora local para la vigencia de las promociones; por omisión la del sistema
    );

    contracts::Result<contracts::CartSummaryDto> get_cart() override;
    contracts::Result<contracts::CartSummaryDto> add_item(
        const std::string& product_id,
        std::int64_t quantity = 1,
        const std::string& notes = ""
    ) override;
    contracts::Result<contracts::CartSummaryDto> update_quantity(
        const std::string& line_id,
        std::int64_t new_quantity
    ) override;
    contracts::Result<contracts::CartSummaryDto> update_item_notes(
        const std::string& line_id,
        const std::string& notes
    ) override;
    contracts::Result<contracts::CartSummaryDto> remove_item(const std::string& line_id) override;
    contracts::OperationResult clear_cart() override;

    // B21: descuento manual de la cuenta.
    contracts::Result<contracts::ManualDiscountPreviewDto> preview_manual_discount(contracts::ManualDiscountKind kind, std::int64_t value) override;
    contracts::Result<contracts::CartSummaryDto> set_manual_discount(const contracts::ManualDiscountRequestDto& request) override;
    contracts::Result<contracts::CartSummaryDto> clear_manual_discount() override;
    // Interno: quién puede autorizar con credenciales (sin él, solo la sesión con permiso aplica descuentos).
    void set_discount_authorizer(std::shared_ptr<IDiscountAuthorizer> authorizer) { authorizer_ = std::move(authorizer); }

    // Helper público para obtener el ID del carrito activo
    contracts::Result<std::string> get_or_create_cart_id();

private:
    contracts::OperationResult check_permission_or_fail(std::string_view perm) const;
    static bool validate_line_notes(const std::string& notes, std::string& error);
    contracts::OperationResult touch_cart(const std::string& cart_id);
    // B21: aplica el descuento guardado sobre el resumen (o lo quita si corresponde) y deja el total neto.
    contracts::OperationResult apply_manual_discount(const std::string& cart_id, contracts::CartSummaryDto& summary);
    contracts::OperationResult reset_manual_discount(const std::string& cart_id, const std::string& notice);
    void audit_removed_discount(const std::string& why, const std::string& authorized_name);
    // B25: impuesto que se suma a los precios sin impuesto, línea por línea sobre su neto con el descuento manual
    // (`manual_cents`) repartido como al cobrar. Solo tiene sentido con el modo agregado.
    contracts::OperationResult added_tax_of(const contracts::CartSummaryDto& summary, std::int64_t manual_cents, std::int64_t& tax_total);

    storage::SqliteDatabase& db_;
    std::shared_ptr<contracts::IAccountService> account_service_;
    std::shared_ptr<contracts::ICatalogService> catalog_service_;
    LocalClock clock_;
    std::shared_ptr<IDiscountAuthorizer> authorizer_;
};

} // namespace app::services

#endif // APP_SERVICES_SQLITE_CART_SERVICE_HPP
