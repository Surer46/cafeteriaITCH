#ifndef APP_CONTRACTS_TAX_SERVICE_HPP
#define APP_CONTRACTS_TAX_SERVICE_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/money.hpp"
#include "app/contracts/price_tax_mode.hpp"
#include "app/contracts/result.hpp"
#include "app/contracts/tax_rate.hpp"

namespace app::contracts {

// ---------------------------------------------------------------------------------------------------------------
// B22: identidad fiscal del negocio e impuestos definidos por el negocio. Nada es específico de un país.
// Los precios tienen el impuesto incluido: configurar impuestos no cambia lo que se cobra. Cada venta guarda su
// propia instantánea; cambiar algo aquí solo afecta a ventas futuras.
// ---------------------------------------------------------------------------------------------------------------

// Los textos fiscales no admiten controles ni caracteres que no se ven; U+200C y U+200D, solo entre dos letras o marcas
// de la misma escritura, en las escrituras que los usan.
struct FiscalDataDto {
    std::string tax_id_label;   // nombre del identificador, por ejemplo «RFC» o «NIF» (2 a 20)
    std::string tax_id;         // su valor (3 a 30: letras, números y marcas de cualquier escritura, espacio, - . / &)
    std::string legal_name;     // razón social (1 a 150)
    std::string tax_regime;     // régimen o categoría fiscal (hasta 100)
    std::string address;        // hasta 200
    std::string postal_code;    // hasta 12 (letras, números y marcas, espacio, -)
    std::string updated_at;     // solo al leer; hora local

    bool empty() const {
        return tax_id_label.empty() && tax_id.empty() && legal_name.empty() && tax_regime.empty() && address.empty() && postal_code.empty();
    }
};

struct TaxDto {
    std::string id;
    std::string name;
    std::int64_t rate_bp{0};   // 1 % = 100; de 0 a 10000
    bool is_active{true};
};

// Dónde se usa un impuesto. Mientras se use no se puede desactivar.
struct TaxUsageDto {
    std::int64_t products{0};     // productos (sin combos) con este impuesto propio
    std::int64_t categories{0};   // categorías que lo tienen por omisión
    std::int64_t combos{0};       // combos con este impuesto propio
    bool card_surcharge{false};   // es el del cargo por tarjeta

    bool in_use() const { return products > 0 || categories > 0 || combos > 0 || card_surcharge; }
};

struct CategoryTaxDto {
    std::string category;
    std::string tax_id;   // vacío = sin impuesto por omisión
};

struct ProductTaxDto {
    std::string product_id;
    std::string tax_id;            // vacío = el de su categoría
    std::string product_key;       // clave de producto (texto libre, hasta 20)
    std::string unit_key;          // clave de unidad (texto libre, hasta 20)
    // Solo al leer:
    std::string category;
    std::string category_tax_label;    // «IVA 16 %» o vacío si la categoría no tiene
    std::string effective_tax_label;   // el que se aplicaría hoy; vacío = sin desglose
};

struct SurchargeTaxDto {
    std::string tax_id;        // vacío = el cargo por tarjeta sale sin desglose
    std::string product_key;   // misma validación que las claves de producto
    std::string unit_key;
};

// Ejemplo con un producto real del catálogo de lo que pagaría el cliente al cambiar de modo (lo calcula el servicio).
struct PriceModeExampleDto {
    bool available{false};         // false: no hay un producto activo con impuesto que mostrar
    std::string product_name;
    std::string tax_label;         // «IVA 16 %»
    Money before{Money::zero()};   // lo que paga el cliente con el modo actual
    Money after{Money::zero()};    // lo que pagaría con el modo nuevo
};

class ITaxService {
public:
    virtual ~ITaxService() = default;

    // Datos fiscales: requieren config.manage. Todo vacío los borra. Bitácora FISCAL_DATA_UPDATED (antes y ahora).
    virtual Result<FiscalDataDto> get_fiscal_data() = 0;
    virtual OperationResult set_fiscal_data(const FiscalDataDto& data) = 0;

    // Lista de impuestos: config.manage o inventory.manage_products (para asignarlos). Por nombre y tasa.
    virtual Result<std::vector<TaxDto>> list_taxes(bool include_inactive = false) = 0;
    // Alta, edición y activación: config.manage. (nombre, tasa) no se repite. Nombre de 1 a 30 caracteres.
    virtual Result<TaxDto> create_tax(const std::string& name, std::int64_t rate_bp) = 0;
    virtual OperationResult update_tax(const std::string& tax_id, const std::string& name, std::int64_t rate_bp) = 0;
    // Desactivar un impuesto en uso se rechaza (el mensaje dice dónde se usa).
    virtual OperationResult set_tax_active(const std::string& tax_id, bool active) = 0;
    virtual Result<TaxUsageDto> get_tax_usage(const std::string& tax_id) = 0;

    // Impuesto por omisión de cada categoría de producto: config.manage. tax_id vacío lo quita.
    virtual Result<std::vector<CategoryTaxDto>> list_category_taxes() = 0;
    virtual OperationResult set_category_tax(const std::string& category, const std::string& tax_id) = 0;

    // Impuesto y claves de un producto o combo: inventory.manage_products.
    virtual Result<ProductTaxDto> get_product_tax(const std::string& product_id) = 0;
    virtual OperationResult set_product_tax(const std::string& product_id, const std::string& tax_id,
                                            const std::string& product_key, const std::string& unit_key) = 0;

    // Impuesto y claves del cargo por tarjeta: config.manage.
    virtual Result<SurchargeTaxDto> get_surcharge_tax() = 0;
    virtual OperationResult set_surcharge_tax(const SurchargeTaxDto& data) = 0;

    // B25: modo de precios. Leerlo: cualquier sesión (la venta y los precios lo muestran). Cambiarlo y ver el ejemplo:
    // config.manage. El cambio se rechaza con un turno abierto; los precios de lista no se ajustan solos; las ventas
    // hechas no cambian. Bitácora PRICE_TAX_MODE_SET (de qué modo a cuál, nada más).
    virtual Result<PriceTaxMode> get_price_tax_mode() = 0;
    virtual Result<PriceModeExampleDto> preview_price_tax_mode(PriceTaxMode target) = 0;
    virtual OperationResult set_price_tax_mode(PriceTaxMode mode) = 0;
};

} // namespace app::contracts

#endif // APP_CONTRACTS_TAX_SERVICE_HPP
