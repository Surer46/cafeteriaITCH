#ifndef APP_CONTRACTS_CART_SERVICE_HPP
#define APP_CONTRACTS_CART_SERVICE_HPP

#include <string>
#include <cstdint>
#include "app/contracts/result.hpp"
#include "app/contracts/dto.hpp"

namespace app::contracts {

class ICartService {
public:
    virtual ~ICartService() = default;

    virtual Result<CartSummaryDto> get_cart() = 0;
    virtual Result<CartSummaryDto> add_item(
        const std::string& product_id,
        std::int64_t quantity = 1,
        const std::string& notes = ""
    ) = 0;
    virtual Result<CartSummaryDto> update_quantity(const std::string& line_id, std::int64_t new_quantity) = 0;
    virtual Result<CartSummaryDto> update_item_notes(const std::string& line_id, const std::string& notes) = 0;
    virtual Result<CartSummaryDto> remove_item(const std::string& line_id) = 0;
    virtual OperationResult clear_cart() = 0;

    // B21: descuento manual de la cuenta completa, antes de cobrar (requiere pos.sell; autorizar requiere además
    // pos.manual_discount en la sesión o en las credenciales de la solicitud).
    virtual Result<ManualDiscountPreviewDto> preview_manual_discount(ManualDiscountKind kind, std::int64_t value) = 0;
    virtual Result<CartSummaryDto> set_manual_discount(const ManualDiscountRequestDto& request) = 0;
    // Quitar no pide autorización.
    virtual Result<CartSummaryDto> clear_manual_discount() = 0;
};

} // namespace app::contracts

#endif // APP_CONTRACTS_CART_SERVICE_HPP
