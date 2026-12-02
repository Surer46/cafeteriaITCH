#include "app/services/mock_services.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_backup_service.hpp"
#include "app/services/sqlite_report_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_inventory_service.hpp"
#include "app/services/sqlite_shift_service.hpp"
#include "app/services/sqlite_cart_service.hpp"
#include "app/services/sqlite_sale_service.hpp"
#include "app/services/sqlite_print_config_service.hpp"
#include "app/services/sqlite_update_service.hpp"
#include "app/services/sqlite_promotion_service.hpp"
#include "app/services/sqlite_refund_service.hpp"
#include "app/services/sqlite_import_service.hpp"
#include "app/services/sqlite_tax_service.hpp"
#include "app/services/sqlite_invoice_data_service.hpp"
#include "app/domain/manual_discount.hpp"
#include "app/services/import_parsing.hpp"
#include "app/services/sqlite_payment_settings_service.hpp"
#include "app/domain/card_surcharge.hpp"
#include "app/services/update_public_keys.hpp"
#include "app/domain/unit_converter.hpp"
#include <algorithm>
#include <limits>
#include <sstream>

namespace app::services {

// --- MockAccountService ---

MockAccountService::MockAccountService() {
    roles_ = {
        {"role-owner", "Dueño", "Acceso total y administración", true, {"all"}},
        {"role-cashier", "Cajero", "Ventas y turnos", true, {"pos.sell", "shift.operate"}},
        {"role-dev", "Desarrollador", "Configuración técnica remota", true, {"backup.dev_config"}}
    };

    contracts::UserDto owner;
    owner.id = "user-01";
    owner.username = "cajero01";
    owner.display_name = "Cajero 01";
    owner.email = "cajero01@cafeteria-itch.edu.mx";
    owner.role_id = "role-cashier";
    owner.role_name = "Cajero";
    owner.is_active = true;
    owner.is_owner = false;
    owner.has_avatar = false;

    users_.push_back(owner);
    current_user_ = owner;
}

contracts::Result<bool> MockAccountService::has_owner() {
    return contracts::Result<bool>::ok(has_owner_);
}

contracts::OperationResult MockAccountService::create_initial_owner(
    const std::string& username,
    const std::string& display_name,
    const std::string& raw_password,
    const std::string& email,
    const std::optional<std::vector<std::uint8_t>>& avatar_bytes
) {
    if (username.empty() || raw_password.empty() || email.empty()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "Usuario, contraseña y correo electrónico son obligatorios"
        );
    }
    contracts::UserDto owner;
    owner.id = "user-owner-01";
    owner.username = username;
    owner.display_name = display_name;
    owner.email = email;
    owner.role_id = "role-owner";
    owner.role_name = "Dueño";
    owner.is_active = true;
    owner.is_owner = true;
    owner.has_avatar = avatar_bytes.has_value();

    if (avatar_bytes.has_value()) {
        user_avatars_[owner.id] = *avatar_bytes;
    }

    users_.push_back(owner);
    current_user_ = owner;
    has_owner_ = true;
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::UserDto> MockAccountService::login(
    const std::string& username,
    const std::string& raw_password
) {
    for (const auto& u : users_) {
        if (u.username == username && u.is_active) {
            current_user_ = u;
            return contracts::Result<contracts::UserDto>::ok(u);
        }
    }
    return contracts::Result<contracts::UserDto>::fail(
        contracts::ErrorCode::NotFound,
        "Usuario o contraseña incorrectos"
    );
}

contracts::OperationResult MockAccountService::logout() {
    current_user_ = std::nullopt;
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::UserDto> MockAccountService::current_user() const {
    if (!current_user_.has_value()) {
        return contracts::Result<contracts::UserDto>::fail(
            contracts::ErrorCode::Forbidden,
            "Sesión no iniciada"
        );
    }
    return contracts::Result<contracts::UserDto>::ok(*current_user_);
}

bool MockAccountService::is_authenticated() const {
    return current_user_.has_value();
}

bool MockAccountService::has_permission(std::string_view permission_key) const {
    if (!current_user_.has_value()) return false;
    if (current_user_->is_owner) return true;
    return true; // En mock permitimos la navegación general
}

contracts::Result<bool> MockAccountService::can_deactivate_user(const std::string& user_id) {
    // Si es el último dueño activo, no se puede desactivar
    int active_owners = 0;
    bool is_target_owner = false;
    for (const auto& u : users_) {
        if (u.is_owner && u.is_active) {
            active_owners++;
            if (u.id == user_id) {
                is_target_owner = true;
            }
        }
    }
    if (is_target_owner && active_owners <= 1) {
        return contracts::Result<bool>::ok(false);
    }
    return contracts::Result<bool>::ok(true);
}

contracts::OperationResult MockAccountService::deactivate_user(const std::string& user_id) {
    auto can_res = can_deactivate_user(user_id);
    if (!can_res.is_success() || !can_res.value()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Conflict,
            "No se puede desactivar a la última cuenta Dueño activa"
        );
    }
    for (auto& u : users_) {
        if (u.id == user_id) {
            u.is_active = false;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Usuario no encontrado");
}

contracts::Result<contracts::UserDto> MockAccountService::create_user(const contracts::CreateUserDto& input) {
    if (input.username.empty() || input.raw_password.empty() || input.email.empty()) {
        return contracts::Result<contracts::UserDto>::fail(contracts::ErrorCode::InvalidInput, "Datos incompletos");
    }
    if (input.role_id == "role-dev") {
        return contracts::Result<contracts::UserDto>::fail(contracts::ErrorCode::Forbidden, "No se puede asignar rol Desarrollador");
    }
    for (const auto& u : users_) {
        if (u.username == input.username) {
            return contracts::Result<contracts::UserDto>::fail(contracts::ErrorCode::Conflict, "Usuario ya existe");
        }
        if (u.email == input.email) {
            return contracts::Result<contracts::UserDto>::fail(contracts::ErrorCode::Conflict, "Correo ya registrado");
        }
    }
    contracts::UserDto u;
    u.id = "user-" + input.username;
    u.username = input.username;
    u.display_name = input.display_name;
    u.email = input.email;
    u.role_id = input.role_id;
    u.role_name = (input.role_id == "role-owner" ? "Dueño" : (input.role_id == "role-cashier" ? "Cajero" : input.role_id));
    u.is_active = true;
    u.is_owner = (input.role_id == "role-owner");
    u.has_avatar = input.avatar_bytes.has_value();

    if (input.avatar_bytes.has_value()) {
        user_avatars_[u.id] = *input.avatar_bytes;
    }

    users_.push_back(u);
    return contracts::Result<contracts::UserDto>::ok(u);
}

contracts::OperationResult MockAccountService::update_user(const contracts::UpdateUserDto& input) {
    for (auto& u : users_) {
        if (u.id == input.user_id) {
            if (u.is_owner && input.is_active.has_value() && !*input.is_active) {
                auto can_deact = can_deactivate_user(input.user_id);
                if (!can_deact.is_success() || !can_deact.value()) {
                    return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, "No se puede desactivar al último Dueño");
                }
            }
            if (input.display_name.has_value()) u.display_name = *input.display_name;
            if (input.email.has_value()) {
                if (input.email->empty()) {
                    return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Correo no puede ser vacío");
                }
                for (const auto& other : users_) {
                    if (other.id != u.id && other.email == *input.email) {
                        return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, "Correo ya registrado por otro usuario");
                    }
                }
                u.email = *input.email;
            }
            if (input.role_id.has_value()) {
                if (input.role_id == "role-dev") {
                    return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, "No se puede asignar rol Desarrollador");
                }
                u.role_id = *input.role_id;
            }
            if (input.is_active.has_value()) u.is_active = *input.is_active;
            if (input.avatar_bytes.has_value()) {
                user_avatars_[u.id] = *input.avatar_bytes;
                u.has_avatar = true;
            }
            if (input.remove_avatar.has_value() && *input.remove_avatar) {
                user_avatars_.erase(u.id);
                u.has_avatar = false;
            }
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Usuario no encontrado");
}

contracts::OperationResult MockAccountService::change_password(
    const std::string& user_id,
    const std::string& new_raw_password
) {
    if (new_raw_password.length() < 4) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Contraseña demasiado corta");
    }
    for (const auto& u : users_) {
        if (u.id == user_id) {
            record_audit_event("PASSWORD_CHANGED", "Cambio de contraseña para " + u.username);
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Usuario no encontrado");
}

contracts::Result<contracts::UserDto> MockAccountService::get_user_by_id(const std::string& user_id) {
    for (const auto& u : users_) {
        if (u.id == user_id) return contracts::Result<contracts::UserDto>::ok(u);
    }
    return contracts::Result<contracts::UserDto>::fail(contracts::ErrorCode::NotFound, "Usuario no encontrado");
}

contracts::Result<std::vector<contracts::UserDto>> MockAccountService::list_users() {
    return contracts::Result<std::vector<contracts::UserDto>>::ok(users_);
}

contracts::Result<std::vector<std::uint8_t>> MockAccountService::get_user_avatar(const std::string& user_id) {
    auto it = user_avatars_.find(user_id);
    if (it != user_avatars_.end()) {
        return contracts::Result<std::vector<std::uint8_t>>::ok(it->second);
    }
    return contracts::Result<std::vector<std::uint8_t>>::fail(contracts::ErrorCode::NotFound, "Avatar no encontrado");
}

contracts::Result<std::vector<contracts::RoleDto>> MockAccountService::list_roles() {
    return contracts::Result<std::vector<contracts::RoleDto>>::ok(roles_);
}

contracts::Result<contracts::RoleDto> MockAccountService::get_role_by_id(const std::string& role_id) {
    for (const auto& r : roles_) {
        if (r.id == role_id) return contracts::Result<contracts::RoleDto>::ok(r);
    }
    return contracts::Result<contracts::RoleDto>::fail(contracts::ErrorCode::NotFound, "Rol no encontrado");
}

contracts::Result<contracts::RoleDto> MockAccountService::create_role(const contracts::CreateRoleDto& input) {
    for (const auto& perm : input.permissions) {
        if (perm == "backup.dev_config") {
            return contracts::Result<contracts::RoleDto>::fail(contracts::ErrorCode::Forbidden, "backup.dev_config no puede ser asignado");
        }
    }
    contracts::RoleDto r;
    r.id = "role-" + input.name;
    r.name = input.name;
    r.description = input.description;
    r.is_system = false;
    r.permissions = input.permissions;
    roles_.push_back(r);
    return contracts::Result<contracts::RoleDto>::ok(r);
}

contracts::OperationResult MockAccountService::update_role(const contracts::UpdateRoleDto& input) {
    if (input.role_id == "role-dev" || input.role_id == "role-owner") {
        return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, "No se pueden modificar roles protegidos del sistema");
    }
    for (const auto& perm : input.permissions) {
        if (perm == "backup.dev_config") {
            return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, "backup.dev_config no puede ser asignado");
        }
    }
    for (auto& r : roles_) {
        if (r.id == input.role_id) {
            r.name = input.name;
            r.description = input.description;
            r.permissions = input.permissions;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Rol no encontrado");
}

contracts::OperationResult MockAccountService::delete_role(const std::string& role_id) {
    for (auto it = roles_.begin(); it != roles_.end(); ++it) {
        if (it->id == role_id) {
            if (it->is_system) {
                return contracts::OperationResult::fail(contracts::ErrorCode::Forbidden, "No se pueden eliminar roles de sistema");
            }
            roles_.erase(it);
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Rol no encontrado");
}

contracts::Result<std::vector<contracts::PermissionDto>> MockAccountService::list_permissions() {
    std::vector<contracts::PermissionDto> list = {
        {"pos.sell", "Registrar ventas y cobrarlas en la caja.", "pos", "Vender y cobrar", "Punto de Venta", 10},
        {"pos.visual_catalog", "Elegir productos desde las tarjetas con imagen, como en un menú.", "pos", "Usar el catálogo con fotos", "Punto de Venta", 20},
        {"pos.notes", "Añadir indicaciones a un producto, por ejemplo: sin azúcar.", "pos", "Escribir notas en un pedido", "Punto de Venta", 30},
        {"pos.reprint", "Volver a imprimir el ticket de una venta ya cobrada.", "pos", "Reimprimir tickets", "Punto de Venta", 40},
        {"pos.manual_discount", "Aplicar o autorizar un descuento manual a la cuenta antes de cobrar, con motivo. Cada descuento queda en la bitácora.", "pos", "Hacer descuentos manuales", "Punto de Venta", 45},
        {"pos.cancel_order", "Vaciar el pedido en curso antes de cobrarlo.", "pos", "Cancelar un pedido sin cobrar", "Punto de Venta", 50},
        {"pos.refund", "Devolver el dinero de piezas ya vendidas. Queda registrado quién lo hizo y por qué.", "pos", "Hacer reembolsos", "Punto de Venta", 65},
        {"inventory.view", "Consultar cuánto hay de cada producto e ingrediente.", "inventory", "Ver existencias", "Inventario", 110},
        {"inventory.manage_products", "Crear, cambiar o dar de baja productos, sus precios y sus recetas.", "inventory", "Administrar productos y recetas", "Inventario", 120},
        {"inventory.restock", "Anotar lo que se compra y cuánto costó, para sumarlo al inventario.", "inventory", "Registrar compras", "Inventario", 130},
        {"inventory.adjust", "Anotar pérdidas, traslados y correcciones del inventario.", "inventory", "Registrar mermas y ajustes", "Inventario", 140},
        {"inventory.manage_thresholds", "Fijar la cantidad mínima de cada ingrediente para que el sistema avise.", "inventory", "Definir avisos de poco inventario", "Inventario", 150},
        {"inventory.promotions", "Crear y cambiar promociones y combos.", "inventory", "Administrar promociones y combos", "Inventario", 160},
        {"shift.operate", "Abrir turno, registrar entradas y salidas de dinero y hacer el corte.", "shift", "Abrir y cerrar caja", "Caja y Reportes", 210},
        {"shift.close_others", "Cerrar el turno que abrió otro usuario. Queda registrado quién lo cerró y de quién era.", "shift", "Cerrar turno de otro usuario", "Caja y Reportes", 215},
        {"cash.open_drawer", "Abrir manualmente el cajón de dinero conectado a la impresora térmica desde Caja. Cada apertura queda registrada en la bitácora.", "cash", "Abrir cajón de dinero", "Caja y Reportes", 218},
        {"reports.view", "Consultar los reportes de ventas e inventario.", "reports", "Ver reportes", "Caja y Reportes", 220},
        {"audit.view", "Consultar el historial de lo que cada persona hizo en el sistema.", "audit", "Ver la bitácora", "Caja y Reportes", 230},
        {"users.manage", "Crear cuentas de usuario, cambiarlas o desactivarlas.", "users", "Administrar cuentas", "BackOffice", 310},
        {"roles.manage", "Crear roles y decidir qué puede hacer cada uno.", "roles", "Administrar roles y permisos", "BackOffice", 320},
        {"config.manage", "Ajustar opciones del negocio, como la impresora y el tamaño del ticket.", "config", "Cambiar la configuración", "BackOffice", 330},
        {"backup.manage", "Activar y ejecutar copias de seguridad de la información.", "backup", "Hacer respaldos", "BackOffice", 340},
        {"backup.restore", "Recuperar la información desde una copia. Reemplaza los datos actuales.", "backup", "Restaurar un respaldo", "BackOffice", 350},
        {"updates.manage", "Buscar, descargar y aceptar actualizaciones del programa.", "updates", "Actualizar el programa", "BackOffice", 360},
        {"backup.dev_config", "Configuración técnica del servidor remoto (exclusivo Desarrollador).", "backup", "Configurar el servidor de respaldos", "BackOffice", 990}
    };
    return contracts::Result<std::vector<contracts::PermissionDto>>::ok(list);
}

contracts::Result<std::vector<contracts::AuditEventDto>> MockAccountService::list_audit_events(const contracts::AuditFilterDto& filter) {
    std::vector<contracts::AuditEventDto> filtered;
    for (const auto& e : audit_events_) {
        if (filter.user_id.has_value() && !filter.user_id->empty() && e.user_id != *filter.user_id) continue;
        if (filter.event_type.has_value() && !filter.event_type->empty() && e.event_type != *filter.event_type) continue;
        filtered.push_back(e);
    }
    return contracts::Result<std::vector<contracts::AuditEventDto>>::ok(filtered);
}

contracts::OperationResult MockAccountService::record_audit_event(
    const std::string& event_type,
    const std::string& details
) {
    contracts::AuditEventDto e;
    e.id = "audit-mock-" + std::to_string(audit_events_.size() + 1);
    e.event_type = event_type;
    e.user_id = current_user_.has_value() ? current_user_->id : "";
    e.username = current_user_.has_value() ? current_user_->username : "";
    e.details = details;
    e.created_at = "2026-09-25 00:00:00";
    audit_events_.push_back(e);
    return contracts::OperationResult::ok();
}

// --- MockCatalogService ---

MockCatalogService::MockCatalogService() {
    products_ = {
        {"prod-1", "SKU-001", "7501001", "Chocolaleche", "Bebidas", contracts::Money::from_major_minor(30, 0), 45, false, true, false},
        {"prod-2", "SKU-002", "7501002", "Torta de Jamón", "Platillos", contracts::Money::from_major_minor(45, 0), 20, true, true, false},
        {"prod-3", "SKU-003", "7501003", "Chilaquiles Rojos", "Platillos", contracts::Money::from_major_minor(65, 0), 15, true, true, false},
        {"prod-4", "SKU-004", "7501004", "Café Americano", "Bebidas", contracts::Money::from_major_minor(25, 0), 100, false, true, false},
        {"prod-5", "SKU-005", "7501005", "Molletes con Queso", "Platillos", contracts::Money::from_major_minor(40, 0), 18, true, true, false}
    };
    // B16: estado y último movimiento de existencias (simulados, con las mismas palabras que el servicio real).
    for (auto& p : products_) {
        p.stock_tracked = true;
        p.stock_status = p.stock_units <= 0 ? "OUT" : (p.stock_units <= 10 ? "LOW" : "OK");
        p.last_movement_at = "2026-09-24 10:00:00";
    }
}

contracts::Result<std::vector<contracts::ProductDto>> MockCatalogService::search_products(
    const std::string& query,
    const std::optional<std::string>& category,
    std::size_t offset,
    std::size_t limit,
    bool include_inactive
) {
    std::vector<contracts::ProductDto> matches;
    for (const auto& p : products_) {
        if (!include_inactive && !p.is_active) continue;
        if (!category.has_value() || p.category == *category) {
            if (query.empty() || p.name.find(query) != std::string::npos || p.sku.find(query) != std::string::npos) {
                matches.push_back(p);
            }
        }
    }
    return contracts::Result<std::vector<contracts::ProductDto>>::ok(matches);
}

contracts::Result<contracts::ProductDto> MockCatalogService::get_product_by_id(const std::string& product_id) {
    for (const auto& p : products_) {
        if (p.id == product_id) return contracts::Result<contracts::ProductDto>::ok(p);
    }
    return contracts::Result<contracts::ProductDto>::fail(contracts::ErrorCode::NotFound, "Producto no encontrado");
}

contracts::Result<contracts::ProductDto> MockCatalogService::get_product_by_sku_or_barcode(const std::string& code) {
    for (const auto& p : products_) {
        if (p.sku == code || p.barcode == code) return contracts::Result<contracts::ProductDto>::ok(p);
    }
    return contracts::Result<contracts::ProductDto>::fail(contracts::ErrorCode::NotFound, "Código no encontrado");
}

contracts::Result<std::vector<std::string>> MockCatalogService::list_categories() {
    return contracts::Result<std::vector<std::string>>::ok({"Todas", "Bebidas", "Platillos", "Snacks"});
}

contracts::Result<contracts::ProductDto> MockCatalogService::create_product(const contracts::CreateProductDto& input) {
    contracts::ProductDto p;
    p.id = "prod-" + std::to_string(products_.size() + 1);
    p.sku = input.sku;
    p.barcode = input.barcode;
    p.name = input.name;
    p.category = input.category;
    p.price = input.price;
    p.is_prepared = input.is_prepared;
    p.is_active = true;
    p.has_image = false;
    p.stock_units = 0;
    // B17: igual que el servicio real: un directo controla existencia por omisión (o si se enlaza un ingrediente);
    // recién creado no tiene existencias ni movimientos. Preparado sin receta o sin control: vacíos.
    if (!input.is_prepared && (input.track_stock || !input.link_ingredient_id.empty())) {
        p.stock_tracked = true;
        p.stock_status = "OUT";
    }
    products_.push_back(p);
    return contracts::Result<contracts::ProductDto>::ok(p);
}

contracts::OperationResult MockCatalogService::update_product(const contracts::UpdateProductDto& input) {
    for (auto& p : products_) {
        if (p.id == input.product_id) {
            if (input.sku.has_value()) p.sku = *input.sku;
            if (input.barcode.has_value()) p.barcode = *input.barcode;
            if (input.name.has_value()) p.name = *input.name;
            if (input.category.has_value()) p.category = *input.category;
            if (input.price.has_value()) p.price = *input.price;
            if (input.is_prepared.has_value()) p.is_prepared = *input.is_prepared;
            if (input.is_active.has_value()) p.is_active = *input.is_active;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Producto no encontrado");
}

contracts::OperationResult MockCatalogService::deactivate_product(const std::string& product_id) {
    for (auto& p : products_) {
        if (p.id == product_id) {
            p.is_active = false;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Producto no encontrado");
}

contracts::OperationResult MockCatalogService::reactivate_product(const std::string& product_id) {
    for (auto& p : products_) {
        if (p.id == product_id) {
            p.is_active = true;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Producto no encontrado");
}

contracts::OperationResult MockCatalogService::set_product_image(
    const std::string& product_id,
    const std::string& mime_type,
    const std::vector<std::uint8_t>& image_bytes
) {
    for (auto& p : products_) {
        if (p.id == product_id) {
            p.has_image = true;
            images_[product_id] = {product_id, mime_type, image_bytes, image_bytes};
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Producto no encontrado");
}

contracts::Result<contracts::ProductImageDto> MockCatalogService::get_product_image(const std::string& product_id) {
    auto it = images_.find(product_id);
    if (it != images_.end()) {
        return contracts::Result<contracts::ProductImageDto>::ok(it->second);
    }
    return contracts::Result<contracts::ProductImageDto>::fail(contracts::ErrorCode::NotFound, "Imagen no encontrada");
}

contracts::OperationResult MockCatalogService::remove_product_image(const std::string& product_id) {
    images_.erase(product_id);
    for (auto& p : products_) {
        if (p.id == product_id) {
            p.has_image = false;
            break;
        }
    }
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::RecipeDto> MockCatalogService::get_recipe(const std::string& product_id) {
    auto it = recipes_.find(product_id);
    if (it != recipes_.end()) {
        return contracts::Result<contracts::RecipeDto>::ok(it->second);
    }
    return contracts::Result<contracts::RecipeDto>::fail(contracts::ErrorCode::NotFound, "Receta no encontrada");
}

contracts::Result<contracts::RecipeCostingDto> MockCatalogService::get_recipe_costing(const std::string& product_id) {
    // Datos simulados (no persistidos): cada unidad base cuesta 0.5 centavos.
    auto rit = recipes_.find(product_id);
    if (rit == recipes_.end()) {
        return contracts::Result<contracts::RecipeCostingDto>::fail(contracts::ErrorCode::NotFound, "Receta no encontrada");
    }
    contracts::RecipeCostingDto dto;
    dto.product_id = product_id;
    dto.recipe_id = rit->second.recipe_id;
    dto.version = rit->second.version;
    for (const auto& p : products_) {
        if (p.id == product_id) dto.price = p.price;
    }
    std::int64_t sum_micro = 0;
    for (const auto& it : rit->second.items) {
        contracts::RecipeCostLineDto line;
        line.ingredient_id = it.ingredient_id;
        line.ingredient_name = it.ingredient_name;
        line.quantity_base_units = it.quantity_base_units;
        line.base_unit = it.base_unit;
        line.basis = contracts::CostBasis::CurrentAverage;
        line.cost_micro = it.quantity_base_units * 5000;
        line.cost = contracts::Money(domain::micro_to_cents(line.cost_micro));
        sum_micro += line.cost_micro;
        dto.lines.push_back(line);
    }
    dto.all_costs_known = true;
    dto.known_cost_subtotal = contracts::Money(domain::micro_to_cents(sum_micro));
    dto.cost_per_portion = dto.known_cost_subtotal;
    dto.margin_known = true;
    dto.margin = dto.price - dto.cost_per_portion;
    auto bp = domain::margin_basis_points(dto.margin.cents(), dto.price.cents());
    if (bp.is_success()) {
        dto.margin_percent_known = true;
        dto.margin_basis_points = bp.value();
    }
    return contracts::Result<contracts::RecipeCostingDto>::ok(dto);
}

contracts::OperationResult MockCatalogService::enable_stock_for_direct_product(const std::string&, const std::string&) {
    return contracts::OperationResult::ok();
}

contracts::OperationResult MockCatalogService::set_recipe(
    const std::string& product_id,
    const std::vector<contracts::RecipeItemDto>& items
) {
    contracts::RecipeDto r;
    r.recipe_id = "rcp-" + product_id;
    r.product_id = product_id;
    r.version = 1;
    r.items = items;
    r.estimated_cost_per_portion = contracts::Money::from_major_minor(10, 0);
    recipes_[product_id] = r;
    return contracts::OperationResult::ok();
}

// --- MockCartService ---

MockCartService::MockCartService() {
    // Inicializar con dos platillos y una bebida según specs.md
    contracts::CartItemDto item1{"line-1", "prod-1", "SKU-001", "Chocolaleche", contracts::Money::from_major_minor(30, 0), 1, contracts::Money::from_major_minor(30, 0)};
    contracts::CartItemDto item2{"line-2", "prod-2", "SKU-002", "Torta de Jamón", contracts::Money::from_major_minor(45, 0), 1, contracts::Money::from_major_minor(45, 0)};
    contracts::CartItemDto item3{"line-3", "prod-3", "SKU-003", "Chilaquiles Rojos", contracts::Money::from_major_minor(65, 0), 1, contracts::Money::from_major_minor(65, 0)};

    cart_.items = {item1, item2, item3};
    recalculate();
}

void MockCartService::recalculate() {
    std::int64_t items_count = 0;
    contracts::Money sum = contracts::Money::zero();
    for (auto& item : cart_.items) {
        item.subtotal = item.unit_price * item.quantity;
        item.line_total = item.subtotal;
        items_count += item.quantity;
        sum += item.subtotal;
    }
    cart_.total_items = items_count;
    cart_.subtotal = sum;
    cart_.discount = contracts::Money::zero();
    cart_.total = sum - cart_.discount;
    if (cart_.has_manual_discount) {   // B21 (simulado)
        const std::int64_t net = cart_.total.cents();
        const std::int64_t amount = cart_.manual_discount_kind == contracts::ManualDiscountKind::Percent
            ? domain::manual_percent_amount(net, cart_.manual_discount_value) : cart_.manual_discount_value;
        cart_.manual_discount = contracts::Money::from_cents(amount > net ? 0 : amount);
        cart_.total = cart_.total - cart_.manual_discount;
    }
    if (cart_.items.empty()) cart_.has_manual_discount = false;
}

contracts::Result<contracts::CartSummaryDto> MockCartService::get_cart() {
    return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
}

contracts::Result<contracts::ManualDiscountPreviewDto> MockCartService::preview_manual_discount(contracts::ManualDiscountKind kind, std::int64_t value) {
    using R = contracts::Result<contracts::ManualDiscountPreviewDto>;
    const std::int64_t net = cart_.subtotal.cents() - cart_.discount.cents();
    const std::int64_t amount = kind == contracts::ManualDiscountKind::Percent ? domain::manual_percent_amount(net, value) : value;
    if (net <= 0 || value <= 0 || amount > net) return R::fail(contracts::ErrorCode::InvalidInput, "Descuento no válido");
    return R::ok({contracts::Money::from_cents(net), contracts::Money::from_cents(amount), contracts::Money::from_cents(net - amount)});
}

contracts::Result<contracts::CartSummaryDto> MockCartService::set_manual_discount(const contracts::ManualDiscountRequestDto& request) {
    auto preview = preview_manual_discount(request.kind, request.value);
    if (!preview.is_success()) return contracts::Result<contracts::CartSummaryDto>::fail(preview.error_code(), preview.error_message());
    cart_.has_manual_discount = true;
    cart_.manual_discount_kind = request.kind;
    cart_.manual_discount_value = request.value;
    cart_.manual_discount_reason = request.reason;
    cart_.manual_discount_authorized_by = "Simulado";
    recalculate();
    return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
}

contracts::Result<contracts::CartSummaryDto> MockCartService::clear_manual_discount() {
    cart_.has_manual_discount = false;
    cart_.manual_discount = contracts::Money::zero();
    recalculate();
    return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
}

contracts::Result<contracts::CartSummaryDto> MockCartService::add_item(const std::string& product_id, std::int64_t quantity, const std::string& notes) {
    for (auto& item : cart_.items) {
        if (item.product_id == product_id && item.notes == notes) {
            item.quantity += quantity;
            recalculate();
            return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
        }
    }
    // Agregar nueva línea
    contracts::CartItemDto item;
    item.line_id = "line-" + std::to_string(cart_.items.size() + 1);
    item.product_id = product_id;
    item.sku = "SKU-NEW";
    item.name = "Artículo agregado";
    item.unit_price = contracts::Money::from_major_minor(25, 0);
    item.quantity = quantity;
    item.notes = notes;
    cart_.items.push_back(item);
    recalculate();
    return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
}

contracts::Result<contracts::CartSummaryDto> MockCartService::update_item_notes(const std::string& line_id, const std::string& notes) {
    for (auto& item : cart_.items) {
        if (item.line_id == line_id) {
            item.notes = notes;
            return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
        }
    }
    return contracts::Result<contracts::CartSummaryDto>::fail(contracts::ErrorCode::NotFound, "Línea de carrito no encontrada");
}

contracts::Result<contracts::CartSummaryDto> MockCartService::update_quantity(const std::string& line_id, std::int64_t new_quantity) {
    for (auto it = cart_.items.begin(); it != cart_.items.end(); ++it) {
        if (it->line_id == line_id) {
            if (new_quantity <= 0) {
                cart_.items.erase(it);
            } else {
                it->quantity = new_quantity;
            }
            recalculate();
            return contracts::Result<contracts::CartSummaryDto>::ok(cart_);
        }
    }
    return contracts::Result<contracts::CartSummaryDto>::fail(contracts::ErrorCode::NotFound, "Línea de carrito no encontrada");
}

contracts::Result<contracts::CartSummaryDto> MockCartService::remove_item(const std::string& line_id) {
    return update_quantity(line_id, 0);
}

contracts::OperationResult MockCartService::clear_cart() {
    cart_.items.clear();
    recalculate();
    return contracts::OperationResult::ok();
}

// --- MockShiftService ---

MockShiftService::MockShiftService() {
    current_shift_.id = "shift-001";
    current_shift_.register_id = "reg-01";
    current_shift_.register_name = "Caja Principal";
    current_shift_.cashier_user_id = "user-01";
    current_shift_.cashier_name = "Cajero 01";
    current_shift_.opened_at = "2026-09-24 08:00:00";
    current_shift_.initial_cash = contracts::Money::from_major_minor(500, 0);
    current_shift_.is_open = true;
}

contracts::Result<contracts::ShiftDto> MockShiftService::get_current_shift() {
    return contracts::Result<contracts::ShiftDto>::ok(current_shift_);
}

contracts::Result<contracts::ShiftDto> MockShiftService::open_shift(
    const std::string& register_id,
    contracts::Money initial_cash
) {
    current_shift_.is_open = true;
    current_shift_.initial_cash = initial_cash;
    return contracts::Result<contracts::ShiftDto>::ok(current_shift_);
}

contracts::ShiftCloseoutDto MockShiftService::build_closeout() const {
    contracts::ShiftCloseoutDto d;
    d.shift_id = current_shift_.id;
    d.register_name = current_shift_.register_name;
    d.opened_by_user_id = current_shift_.cashier_user_id;
    d.opened_by_name = current_shift_.cashier_name;
    d.opened_at = current_shift_.opened_at;
    d.initial_cash = current_shift_.initial_cash;
    d.sales_count = 12;
    d.gross_sales = contracts::Money::from_major_minor(3000, 0);
    d.discount_total = contracts::Money::from_major_minor(70, 0);
    d.net_sales = contracts::Money::from_major_minor(2930, 0);
    d.cash_sales = contracts::Money::from_major_minor(2000, 0);
    d.card_sales = contracts::Money::from_major_minor(930, 0);
    std::int64_t in = 0, out = 0;
    for (const auto& m : movements_) (m.kind == contracts::CashMovementKind::Inflow ? in : out) += m.amount.cents();
    d.cash_inflows = contracts::Money::from_cents(in);
    d.cash_outflows = contracts::Money::from_cents(out);
    d.expected_cash = contracts::Money::from_cents(d.initial_cash.cents() + d.cash_sales.cents() + in - out);
    d.movements = movements_;
    return d;
}

contracts::OperationResult MockShiftService::close_shift(contracts::Money final_cash) {
    auto r = close_shift_with_count("", final_cash, "Sin motivo registrado");
    if (!r.is_success()) return contracts::OperationResult::fail(r.error_code(), r.error_message());
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::ShiftCloseoutDto> MockShiftService::preview_closeout(const std::string&) {
    return contracts::Result<contracts::ShiftCloseoutDto>::ok(build_closeout());
}

contracts::Result<contracts::ShiftCloseoutDto> MockShiftService::close_shift_with_count(
    const std::string&, contracts::Money counted_cash, const std::string& reason) {
    using R = contracts::Result<contracts::ShiftCloseoutDto>;
    if (!current_shift_.is_open) return R::fail(contracts::ErrorCode::Conflict, "Ese turno ya fue cerrado. No se puede cerrar dos veces.");
    auto d = build_closeout();
    d.difference_cents = counted_cash.cents() - d.expected_cash.cents();
    if (d.difference_cents != 0 && reason.size() < 3)
        return R::fail(contracts::ErrorCode::InvalidInput, "Indica el motivo de la diferencia (de 3 a 200 caracteres)");
    d.is_closed = true;
    d.snapshot_saved = true;
    d.closed_at = "2026-09-24 22:00:00";
    d.closed_by_user_id = current_shift_.cashier_user_id;
    d.closed_by_name = current_shift_.cashier_name;
    d.counted_cash = counted_cash;
    d.difference_reason = d.difference_cents != 0 ? reason : "";
    current_shift_.is_open = false;
    closed_.push_back(d);
    return R::ok(d);
}

contracts::Result<contracts::ShiftCloseoutDto> MockShiftService::get_closeout(const std::string& shift_id) {
    for (const auto& c : closed_) if (c.shift_id == shift_id) return contracts::Result<contracts::ShiftCloseoutDto>::ok(c);
    if (shift_id == current_shift_.id) return contracts::Result<contracts::ShiftCloseoutDto>::ok(build_closeout());
    return contracts::Result<contracts::ShiftCloseoutDto>::fail(contracts::ErrorCode::NotFound, "No se encontró ese turno");
}

contracts::Result<contracts::ClosedShiftListDto> MockShiftService::list_closed_shifts(const std::string&, const std::string&, int) {
    contracts::ClosedShiftListDto l;
    l.items = closed_;
    for (auto& i : l.items) i.movements.clear();
    return contracts::Result<contracts::ClosedShiftListDto>::ok(l);
}

contracts::Result<contracts::CashMovementDto> MockShiftService::record_cash_movement(
    contracts::CashMovementKind kind, contracts::Money amount, const std::string& description) {
    using R = contracts::Result<contracts::CashMovementDto>;
    if (!current_shift_.is_open) return R::fail(contracts::ErrorCode::NotFound, "Abre un turno antes de registrar movimientos de caja");
    if (amount.cents() <= 0) return R::fail(contracts::ErrorCode::InvalidInput, "El importe debe ser mayor que cero");
    if (description.size() < 3) return R::fail(contracts::ErrorCode::InvalidInput, "Escribe una descripción de 3 a 200 caracteres");
    if (kind == contracts::CashMovementKind::Outflow && amount.cents() > build_closeout().expected_cash.cents())
        return R::fail(contracts::ErrorCode::InvalidInput, "No hay tanto efectivo en caja para esa salida");
    contracts::CashMovementDto m;
    m.id = "cmov-mock-" + std::to_string(movements_.size() + 1);
    m.kind = kind;
    m.amount = amount;
    m.description = description;
    m.created_at = "2026-09-24 12:00:00";
    movements_.push_back(m);
    return R::ok(m);
}

// --- MockInventoryService ---

MockInventoryService::MockInventoryService() {
    ingredients_ = {
        {"ing-1", "Limón con cáscara", "MASS", "mg", 500000, 1000000},
        {"ing-2", "Leche entera", "VOLUME", "ml", 5000, 2000},
        {"ing-3", "Café de grano", "MASS", "mg", 3500000, 1000000},
        {"ing-4", "Jamón de pavo", "MASS", "mg", 1200000, 500000},
        {"ing-5", "Totopos de maíz", "MASS", "mg", 4000000, 1500000}
    };
}

contracts::Result<contracts::IngredientDto> MockInventoryService::create_ingredient(const contracts::CreateIngredientDto& input) {
    contracts::IngredientDto ing;
    ing.id = "ing-" + std::to_string(ingredients_.size() + 1);
    ing.name = input.name;
    ing.unit_dimension = input.unit_dimension;
    ing.base_unit = input.base_unit;
    ing.current_stock_base = 0;
    ing.low_stock_threshold_base = input.low_stock_threshold_base;
    ingredients_.push_back(ing);
    return contracts::Result<contracts::IngredientDto>::ok(ing);
}

contracts::OperationResult MockInventoryService::update_ingredient(const contracts::UpdateIngredientDto& input) {
    for (auto& ing : ingredients_) {
        if (ing.id == input.ingredient_id) {
            if (input.name.has_value()) ing.name = *input.name;
            if (input.low_stock_threshold_base.has_value()) ing.low_stock_threshold_base = *input.low_stock_threshold_base;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Ingrediente no encontrado");
}

contracts::Result<std::vector<contracts::IngredientDto>> MockInventoryService::list_ingredients() {
    return contracts::Result<std::vector<contracts::IngredientDto>>::ok(ingredients_);
}

contracts::Result<contracts::IngredientDto> MockInventoryService::get_ingredient(const std::string& ingredient_id) {
    for (const auto& ing : ingredients_) {
        if (ing.id == ingredient_id) return contracts::Result<contracts::IngredientDto>::ok(ing);
    }
    return contracts::Result<contracts::IngredientDto>::fail(contracts::ErrorCode::NotFound, "Ingrediente no encontrado");
}

contracts::Result<std::vector<contracts::StockAlertDto>> MockInventoryService::get_stock_alerts() {
    std::vector<contracts::StockAlertDto> alerts;
    for (const auto& ing : ingredients_) {
        if (ing.current_stock_base <= ing.low_stock_threshold_base) {
            alerts.push_back({ing.id, ing.name, ing.current_stock_base, ing.low_stock_threshold_base, ing.base_unit});
        }
    }
    return contracts::Result<std::vector<contracts::StockAlertDto>>::ok(alerts);
}

contracts::Result<contracts::ShoppingListDto> MockInventoryService::get_shopping_list() {
    contracts::ShoppingListDto list;
    list.generated_at = "2026-01-01 00:00:00";
    list.printed_by = "Simulado";
    std::vector<contracts::ShoppingListItemDto> low_items;
    for (const auto& ing : ingredients_) {
        contracts::ShoppingListItemDto it;
        it.ingredient_id = ing.id;
        it.name = ing.name;
        it.unit_dimension = ing.unit_dimension;
        it.base_unit = ing.base_unit;
        it.current_stock_base = ing.current_stock_base;
        it.threshold_base = ing.low_stock_threshold_base;
        if (ing.current_stock_base <= 0) {
            it.stock_status = "OUT";
            list.items.push_back(it);
        } else if (ing.low_stock_threshold_base > 0 && ing.current_stock_base <= ing.low_stock_threshold_base) {
            it.stock_status = "LOW";
            low_items.push_back(it);
        }
    }
    list.items.insert(list.items.end(), low_items.begin(), low_items.end());
    return contracts::Result<contracts::ShoppingListDto>::ok(list);
}

contracts::OperationResult MockInventoryService::update_low_stock_threshold(
    const std::string& ingredient_id,
    std::int64_t new_threshold_base
) {
    for (auto& ing : ingredients_) {
        if (ing.id == ingredient_id) {
            ing.low_stock_threshold_base = new_threshold_base;
            return contracts::OperationResult::ok();
        }
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Ingrediente no encontrado");
}

contracts::OperationResult MockInventoryService::register_purchase_entry(
    const std::string& ingredient_id,
    std::int64_t quantity_purchased,
    const std::string& purchase_unit,
    contracts::Money total_cost
) {
    // Servicio simulado: solo para desarrollar la interfaz. No persiste nada.
    auto base = domain::UnitConverter::to_base_units(quantity_purchased, purchase_unit);
    if (!base.is_success() || base.value() <= 0 || total_cost.cents() < 0) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Compra inválida");
    }
    for (auto& ing : ingredients_) {
        if (ing.id != ingredient_id) continue;
        auto next = domain::valuation_after_purchase(state_for(ing), base.value(), total_cost.cents());
        if (!next.is_success()) {
            return contracts::OperationResult::fail(next.error_code(), next.error_message());
        }
        states_[ing.id] = next.value();
        ing.current_stock_base = next.value().stock;
        contracts::PurchaseEntryRecordDto p;
        p.id = "pe-mock-" + std::to_string(purchases_.size() + 1);
        p.ingredient_id = ing.id;
        p.ingredient_name = ing.name;
        p.quantity_purchased = quantity_purchased;
        p.purchase_unit = purchase_unit;
        p.total_cost = total_cost;
        p.base_units_purchased = base.value();
        p.base_unit = ing.base_unit;
        p.created_at = "2026-11-12 09:00:00";
        p.actor_user_id = "user-mock";
        p.actor_name = "Usuario simulado";
        purchases_.insert(purchases_.begin(), p);
        contracts::StockMovementDto m;
        m.id = "sm-mock-" + std::to_string(movements_.size() + 1);
        m.ingredient_id = ing.id;
        m.ingredient_name = ing.name;
        m.movement_type = "PURCHASE";
        m.quantity_base_units = base.value();
        m.base_unit = ing.base_unit;
        m.reason = "Entrada de compra";
        m.created_at = p.created_at;
        m.actor_user_id = p.actor_user_id;
        m.actor_name = p.actor_name;
        movements_.insert(movements_.begin(), m);
        return contracts::OperationResult::ok();
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Ingrediente no encontrado");
}

contracts::OperationResult MockInventoryService::apply_mock_change(
    const char* type, const std::string& ingredient_id, std::int64_t signed_quantity,
    const std::string& unit, const std::string& reason
) {
    // Servicio simulado: mismas reglas visibles que el real, sin persistencia.
    if (reason.find_first_not_of(" \t\r\n") == std::string::npos) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "El motivo es obligatorio");
    }
    if (signed_quantity == 0 || signed_quantity == std::numeric_limits<std::int64_t>::min()) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Cantidad inválida");
    }
    const std::int64_t magnitude = signed_quantity < 0 ? -signed_quantity : signed_quantity;
    for (auto& ing : ingredients_) {
        if (ing.id != ingredient_id) continue;
        if (!domain::UnitConverter::are_compatible(unit, ing.base_unit)) {
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Unidad incompatible");
        }
        auto base = domain::UnitConverter::to_base_units(magnitude, unit);
        if (!base.is_success() || base.value() <= 0) {
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Cantidad inválida");
        }
        const std::int64_t delta = signed_quantity < 0 ? -base.value() : base.value();
        auto next = delta < 0
            ? domain::valuation_after_outflow(state_for(ing), -delta)
            : domain::valuation_after_inflow_adjustment(state_for(ing), delta);
        if (!next.is_success()) {
            return contracts::OperationResult::fail(next.error_code(), next.error_message());
        }
        states_[ing.id] = next.value();
        ing.current_stock_base = next.value().stock;
        contracts::StockMovementDto m;
        m.id = "sm-mock-" + std::to_string(movements_.size() + 1);
        m.ingredient_id = ing.id;
        m.ingredient_name = ing.name;
        m.movement_type = type;
        m.quantity_base_units = delta;
        m.base_unit = ing.base_unit;
        m.reason = reason;
        m.created_at = "2026-11-12 09:00:00";
        m.actor_user_id = "user-mock";
        m.actor_name = "Usuario simulado";
        movements_.insert(movements_.begin(), m);
        return contracts::OperationResult::ok();
    }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "Ingrediente no encontrado");
}

contracts::OperationResult MockInventoryService::register_waste(
    const std::string& ingredient_id, std::int64_t quantity, const std::string& unit, const std::string& reason
) {
    if (quantity <= 0) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "La cantidad debe ser positiva");
    }
    return apply_mock_change("WASTE", ingredient_id, -quantity, unit, reason);
}

contracts::OperationResult MockInventoryService::register_adjustment(
    const std::string& ingredient_id, std::int64_t signed_quantity, const std::string& unit, const std::string& reason
) {
    return apply_mock_change("ADJUSTMENT", ingredient_id, signed_quantity, unit, reason);
}

domain::StockState& MockInventoryService::state_for(const contracts::IngredientDto& ing) {
    auto it = states_.find(ing.id);
    if (it == states_.end()) {
        domain::StockState s;
        s.stock = ing.current_stock_base; // existencia inicial simulada, sin costo conocido
        it = states_.emplace(ing.id, s).first;
    }
    return it->second;
}

contracts::Result<contracts::IngredientCostDto> MockInventoryService::get_ingredient_cost(
    const std::string& ingredient_id, std::int64_t quantity_base_units
) {
    for (const auto& ing : ingredients_) {
        if (ing.id != ingredient_id) continue;
        contracts::IngredientCostDto dto;
        dto.ingredient_id = ing.id;
        dto.quantity_base_units = quantity_base_units;
        dto.stock_base_units = ing.current_stock_base;
        const auto& st = state_for(ing);
        auto cost = domain::cost_micro_for_quantity(st, quantity_base_units);
        if (cost.is_success()) {
            dto.known = true;
            dto.basis = cost.value().from_last_known ? contracts::CostBasis::LastKnown : contracts::CostBasis::CurrentAverage;
            dto.cost_for_quantity_micro = cost.value().micro;
            dto.cost_for_quantity = contracts::Money(domain::micro_to_cents(cost.value().micro));
            dto.stock_value = contracts::Money(domain::micro_to_cents(st.value_micro));
        }
        return contracts::Result<contracts::IngredientCostDto>::ok(dto);
    }
    return contracts::Result<contracts::IngredientCostDto>::fail(contracts::ErrorCode::NotFound, "Ingrediente no encontrado");
}

contracts::Result<std::vector<contracts::StockMovementDto>> MockInventoryService::list_stock_movements(
    const contracts::StockMovementFilterDto& filter
) {
    std::vector<contracts::StockMovementDto> out;
    const std::size_t limit = filter.limit <= 0 ? 100 : (filter.limit > 500 ? 500 : static_cast<std::size_t>(filter.limit));
    for (const auto& m : movements_) {
        if (!filter.ingredient_id.empty() && m.ingredient_id != filter.ingredient_id) continue;
        if (!filter.movement_type.empty() && m.movement_type != filter.movement_type) continue;
        out.push_back(m);
        if (out.size() >= limit) break;
    }
    return contracts::Result<std::vector<contracts::StockMovementDto>>::ok(out);
}

contracts::Result<std::vector<contracts::PurchaseEntryRecordDto>> MockInventoryService::list_purchase_entries(
    const contracts::PurchaseEntryFilterDto& filter
) {
    std::vector<contracts::PurchaseEntryRecordDto> out;
    const std::size_t limit = filter.limit <= 0 ? 100 : (filter.limit > 500 ? 500 : static_cast<std::size_t>(filter.limit));
    for (const auto& p : purchases_) {
        if (!filter.ingredient_id.empty() && p.ingredient_id != filter.ingredient_id) continue;
        out.push_back(p);
        if (out.size() >= limit) break;
    }
    return contracts::Result<std::vector<contracts::PurchaseEntryRecordDto>>::ok(out);
}

// --- MockSaleService ---

MockSaleService::MockSaleService() {}

contracts::Result<contracts::SaleConfirmationDto> MockSaleService::confirm_sale(
    contracts::PaymentMethod payment_method,
    contracts::Money cash_received,
    const std::string&
) {
    contracts::SaleConfirmationDto confirmation;
    confirmation.sale_id = "sale-" + std::to_string(next_folio_);
    confirmation.folio = "TK-" + std::to_string(next_folio_++);
    confirmation.total = contracts::Money::from_major_minor(140, 0);
    confirmation.cash_received = cash_received;
    confirmation.change = cash_received >= confirmation.total ? cash_received - confirmation.total : contracts::Money::zero();
    confirmation.payment_method = payment_method;
    confirmation.created_at = "2026-09-24 12:00:00";
    return contracts::Result<contracts::SaleConfirmationDto>::ok(confirmation);
}

contracts::Result<contracts::SaleConfirmationDto> MockSaleService::get_sale_by_folio(const std::string& folio) {
    contracts::SaleConfirmationDto confirmation;
    confirmation.sale_id = "sale-1001";
    confirmation.folio = folio;
    confirmation.total = contracts::Money::from_major_minor(140, 0);
    return contracts::Result<contracts::SaleConfirmationDto>::ok(confirmation);
}

contracts::Result<contracts::TicketDto> MockSaleService::get_ticket(const std::string& folio) {
    contracts::TicketDto ticket;
    ticket.folio = folio;
    ticket.created_at = "2026-09-24 12:00:00";
    ticket.cashier_name = "Cajero de Prueba";
    ticket.items = {
        {"Chilaquiles Rojos", 2, contracts::Money::from_major_minor(55, 0), contracts::Money::from_major_minor(110, 0), "sin cebolla"},
        {"Café Americano", 1, contracts::Money::from_major_minor(25, 0), contracts::Money::from_major_minor(25, 0), "con hielo"}
    };
    ticket.subtotal = contracts::Money::from_major_minor(135, 0);
    ticket.total = contracts::Money::from_major_minor(135, 0);
    ticket.payment_method = contracts::PaymentMethod::Efectivo;
    ticket.cash_received = contracts::Money::from_major_minor(200, 0);
    ticket.change = contracts::Money::from_major_minor(65, 0);
    return contracts::Result<contracts::TicketDto>::ok(ticket);
}

contracts::Result<contracts::CheckoutPreviewDto> MockSaleService::preview_checkout(contracts::PaymentMethod payment_method) {
    contracts::CheckoutPreviewDto dto;
    dto.payment_method = payment_method;
    dto.products_total = contracts::Money::from_major_minor(140, 0);
    dto.charged_total = dto.products_total;
    if (payment_method == contracts::PaymentMethod::Tarjeta) {
        std::int64_t surcharge = 0;
        domain::card_surcharge_cents(dto.products_total.cents(), surcharge_bp_, surcharge_fixed_, surcharge);
        dto.percent_hundredths = surcharge_bp_;
        dto.fixed = contracts::Money::from_cents(surcharge_fixed_);
        dto.card_surcharge = contracts::Money::from_cents(surcharge);
        dto.charged_total = dto.products_total + dto.card_surcharge;
    }
    return contracts::Result<contracts::CheckoutPreviewDto>::ok(dto);
}

contracts::Result<contracts::Money> MockPaymentSettingsService::preview_card_surcharge(
    std::int64_t percent_hundredths, contracts::Money fixed, contracts::Money sale_amount) {
    using R = contracts::Result<contracts::Money>;
    if (percent_hundredths < 0 || percent_hundredths > domain::kMaxCardSurchargeHundredths)
        return R::fail(contracts::ErrorCode::InvalidInput, "El porcentaje del cargo por tarjeta debe estar entre 0 % y 20.00 %.");
    if (fixed.cents() < 0 || fixed.cents() > domain::kMaxCardSurchargeFixedCents)
        return R::fail(contracts::ErrorCode::InvalidInput, "El monto fijo del cargo por tarjeta debe estar entre $0.00 y $100.00.");
    std::int64_t out = 0;
    if (!domain::card_surcharge_cents(sale_amount.cents(), percent_hundredths, fixed.cents(), out))
        return R::fail(contracts::ErrorCode::InvalidInput, "El importe de la venta de ejemplo no es válido.");
    return R::ok(contracts::Money::from_cents(out));
}

contracts::Result<contracts::CardSurchargeConfigDto> MockPaymentSettingsService::get_card_surcharge_config() {
    return contracts::Result<contracts::CardSurchargeConfigDto>::ok(config_);
}

contracts::OperationResult MockPaymentSettingsService::set_card_surcharge_config(std::int64_t percent_hundredths, contracts::Money fixed) {
    if (percent_hundredths < 0 || percent_hundredths > domain::kMaxCardSurchargeHundredths)
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "El porcentaje del cargo por tarjeta debe estar entre 0 % y 20.00 %.");
    if (fixed.cents() < 0 || fixed.cents() > domain::kMaxCardSurchargeFixedCents)
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "El monto fijo del cargo por tarjeta debe estar entre $0.00 y $100.00.");
    config_.percent_hundredths = percent_hundredths;
    config_.fixed = fixed;
    config_.updated_at = "2026-09-24 12:00:00";
    return contracts::OperationResult::ok();
}

MockRefundService::MockRefundService() {
    sale_.sale_id = "sale-mock-1";
    sale_.folio = "V-20260924-1001";
    sale_.created_at = "2026-09-24 12:00:00";
    sale_.cashier_name = "Cajero de Prueba";
    sale_.payment_method = contracts::PaymentMethod::Efectivo;
    contracts::SaleLineDetailDto a;
    a.sale_item_id = "line-mock-1"; a.product_id = "prod-3"; a.product_name = "Chilaquiles Rojos"; a.is_prepared = true; a.has_prepared_parts = true;
    a.quantity_sold = 2; a.quantity_refundable = 2;
    a.unit_price = contracts::Money::from_major_minor(55, 0); a.subtotal = contracts::Money::from_major_minor(110, 0);
    a.net_paid = a.subtotal;
    contracts::SaleLineDetailDto b;
    b.sale_item_id = "line-mock-2"; b.product_id = "prod-4"; b.product_name = "Café Americano"; b.is_prepared = true; b.has_prepared_parts = true;
    b.quantity_sold = 1; b.quantity_refundable = 1;
    b.unit_price = contracts::Money::from_major_minor(25, 0); b.subtotal = b.unit_price; b.net_paid = b.subtotal;
    sale_.lines = {a, b};
    sale_.products_total = contracts::Money::from_major_minor(135, 0);
    sale_.charged_total = sale_.products_total;
    sale_.can_refund = true;
}

contracts::Result<contracts::SaleDetailDto> MockRefundService::get_sale_for_refund(const std::string& folio) {
    if (folio != sale_.folio) return contracts::Result<contracts::SaleDetailDto>::fail(contracts::ErrorCode::NotFound, "No se encontró la venta con el folio " + folio + ".");
    auto d = sale_;
    d.refunds = refunds_;
    return contracts::Result<contracts::SaleDetailDto>::ok(d);
}

contracts::Result<contracts::RefundDto> MockRefundService::refund_sale(const contracts::RefundRequestDto& request) {
    return run(request, false, nullptr);
}

contracts::Result<contracts::RefundPreviewDto> MockRefundService::preview_refund(const contracts::RefundRequestDto& request) {
    using PR = contracts::Result<contracts::RefundPreviewDto>;
    std::string reason_error;
    auto r = run(request, true, &reason_error);
    if (!r.is_success()) return PR::fail(r.error_code(), r.error_message());
    contracts::RefundPreviewDto p;
    p.amount = r.value().amount;
    p.lines = r.value().lines;
    p.payment_method = r.value().payment_method;
    p.returns_cash = r.value().payment_method == contracts::PaymentMethod::Efectivo;
    p.reason_error = reason_error;
    return PR::ok(std::move(p));
}

contracts::Result<contracts::RefundDto> MockRefundService::run(const contracts::RefundRequestDto& request, bool dry_run, std::string* reason_error) {
    using R = contracts::Result<contracts::RefundDto>;
    if (request.folio != sale_.folio) return R::fail(contracts::ErrorCode::NotFound, "No se encontró la venta con el folio " + request.folio + ".");
    if (request.reason.size() < 3 || request.reason.size() > 200) {
        if (!dry_run) return R::fail(contracts::ErrorCode::InvalidInput, "Escribe el motivo del reembolso (de 3 a 200 caracteres).");
        if (reason_error) *reason_error = "Escribe el motivo del reembolso (de 3 a 200 caracteres).";
    }
    if (request.lines.empty()) return R::fail(contracts::ErrorCode::InvalidInput, "Elige al menos una pieza para reembolsar.");
    if (!dry_run && !request.idempotency_key.empty()) {
        for (const auto& r : refunds_) if (r.reason == request.reason && r.refund_id == "refund-key-" + request.idempotency_key) return R::ok(r);
    }
    contracts::RefundDto dto;
    dto.refund_id = request.idempotency_key.empty() ? "refund-mock-" + std::to_string(refunds_.size() + 1) : "refund-key-" + request.idempotency_key;
    dto.refund_folio = sale_.folio + "-R" + std::to_string(refunds_.size() + 1);
    dto.sale_folio = sale_.folio;
    dto.created_at = "2026-09-24 12:30:00";
    dto.user_name = "Dueño de Prueba";
    dto.payment_method = sale_.payment_method;
    dto.reason = request.reason;
    auto work_lines = sale_.lines;   // la vista previa no cambia nada
    std::int64_t total = 0;
    for (const auto& rl : request.lines) {
        contracts::SaleLineDetailDto* line = nullptr;
        for (auto& l : work_lines) if (l.sale_item_id == rl.sale_item_id) line = &l;
        if (!line) return R::fail(contracts::ErrorCode::InvalidInput, "Una de las líneas elegidas no pertenece a la venta " + sale_.folio + ".");
        if (rl.quantity <= 0 || rl.quantity > line->quantity_refundable)
            return R::fail(contracts::ErrorCode::InvalidInput, "No se pueden reembolsar " + std::to_string(rl.quantity) + " pieza(s) de " + line->product_name + ": solo quedan " + std::to_string(line->quantity_refundable) + " por reembolsar.");
        const std::int64_t net = line->net_paid.cents();
        auto cum = [&](std::int64_t n) { return n >= line->quantity_sold ? net : (net * n) / line->quantity_sold; };
        const std::int64_t amount = cum(line->quantity_refunded + rl.quantity) - cum(line->quantity_refunded);
        line->quantity_refunded += rl.quantity;
        line->quantity_refundable -= rl.quantity;
        line->net_refunded = line->net_refunded + contracts::Money::from_cents(amount);
        total += amount;
        dto.lines.push_back(contracts::RefundLineDto{rl.sale_item_id, line->product_name, rl.quantity, contracts::Money::from_cents(amount), rl.already_prepared});
    }
    dto.amount = contracts::Money::from_cents(total);
    if (dry_run) { dto.refund_id.clear(); return R::ok(dto); }
    sale_.lines = work_lines;
    sale_.refunded_total = sale_.refunded_total + dto.amount;
    refunds_.push_back(dto);
    return R::ok(dto);
}

contracts::Result<std::vector<contracts::RefundDto>> MockRefundService::list_refunds(const std::string& sale_folio) {
    if (sale_folio != sale_.folio) return contracts::Result<std::vector<contracts::RefundDto>>::fail(contracts::ErrorCode::NotFound, "No se encontró la venta con el folio " + sale_folio + ".");
    return contracts::Result<std::vector<contracts::RefundDto>>::ok(refunds_);
}

contracts::Result<contracts::RefundDto> MockRefundService::get_refund(const std::string& refund_id) {
    for (const auto& r : refunds_) if (r.refund_id == refund_id) return contracts::Result<contracts::RefundDto>::ok(r);
    return contracts::Result<contracts::RefundDto>::fail(contracts::ErrorCode::NotFound, "No se encontró ese reembolso.");
}

contracts::Result<std::vector<contracts::TicketSummaryDto>> MockSaleService::get_recent_tickets(int limit) {
    (void)limit;
    std::vector<contracts::TicketSummaryDto> list;
    contracts::TicketSummaryDto item;
    item.folio = "V-20260924-1001";
    item.created_at = "2026-09-24 12:00:00";
    item.total = contracts::Money::from_major_minor(135, 0);
    item.cashier_name = "Cajero de Prueba";
    item.payment_method = contracts::PaymentMethod::Efectivo;
    item.items_count = 3;
    list.push_back(item);
    return contracts::Result<std::vector<contracts::TicketSummaryDto>>::ok(list);
}

// --- MockReportService ---

MockReportService::MockReportService() {}

contracts::Result<contracts::DailySalesReportDto> MockReportService::get_daily_sales_summary(const std::string& date_iso) {
    contracts::DailySalesReportDto report;
    report.date = date_iso;
    report.total_sales_count = 12;
    report.total_amount = contracts::Money::from_major_minor(2930, 0);
    report.cash_amount = contracts::Money::from_major_minor(2000, 0);
    report.card_amount = contracts::Money::from_major_minor(930, 0);
    report.transfer_amount = contracts::Money::zero();
    report.payments_total = contracts::Money::from_major_minor(2930, 0);
    report.payments_mismatch_cents = 0;
    return contracts::Result<contracts::DailySalesReportDto>::ok(report);
}

contracts::Result<contracts::SalesByDayReportDto> MockReportService::sales_by_day(const std::string& f, const std::string& t) {
    contracts::SalesByDayReportDto r; r.from_date = f; r.to_date = t;
    contracts::SalesByDayRowDto row; row.date = f; row.sales_count = 12;
    row.gross = contracts::Money::from_major_minor(3000, 0); row.discount = contracts::Money::from_major_minor(70, 0);
    row.net = contracts::Money::from_major_minor(2930, 0); row.cash = contracts::Money::from_major_minor(2000, 0);
    row.card = contracts::Money::from_major_minor(930, 0);
    r.rows.push_back(row);
    r.totals.sales_count = 12; r.totals.gross = row.gross; r.totals.discount = row.discount; r.totals.net = row.net;
    r.totals.cash = row.cash; r.totals.card = row.card; r.totals.payments_total = row.net;
    return contracts::Result<contracts::SalesByDayReportDto>::ok(r);
}
contracts::Result<contracts::SalesByProductReportDto> MockReportService::sales_by_product(const std::string& f, const std::string& t) {
    contracts::SalesByProductReportDto r; r.from_date = f; r.to_date = t;
    contracts::SalesByProductRowDto row; row.product_id = "prod-1"; row.product_name = "Café americano"; row.pieces = 20;
    row.gross = contracts::Money::from_major_minor(600, 0); row.net = row.gross;
    r.rows.push_back(row);
    r.totals.sales_count = 12; r.totals.pieces = 20; r.totals.gross = row.gross; r.totals.net = row.net; r.totals.payments_total = row.net; r.totals.cash = row.net;
    return contracts::Result<contracts::SalesByProductReportDto>::ok(r);
}
contracts::Result<contracts::SalesByPaymentReportDto> MockReportService::sales_by_payment_method(const std::string& f, const std::string& t) {
    contracts::SalesByPaymentReportDto r; r.from_date = f; r.to_date = t;
    r.rows.push_back({"EFECTIVO", 8, contracts::Money::from_major_minor(2000, 0)});
    r.rows.push_back({"TARJETA", 4, contracts::Money::from_major_minor(930, 0)});
    r.totals.sales_count = 12; r.totals.net = contracts::Money::from_major_minor(2930, 0); r.totals.payments_total = r.totals.net;
    return contracts::Result<contracts::SalesByPaymentReportDto>::ok(r);
}
contracts::Result<contracts::SalesByCashierReportDto> MockReportService::sales_by_cashier(const std::string& f, const std::string& t) {
    contracts::SalesByCashierReportDto r; r.from_date = f; r.to_date = t;
    contracts::SalesByCashierRowDto row; row.user_id = "user-01"; row.cashier_name = "Cajero 01"; row.sales_count = 12;
    row.gross = contracts::Money::from_major_minor(3000, 0); row.discount = contracts::Money::from_major_minor(70, 0);
    row.net = contracts::Money::from_major_minor(2930, 0);
    r.rows.push_back(row);
    r.totals.sales_count = 12; r.totals.gross = row.gross; r.totals.discount = row.discount; r.totals.net = row.net; r.totals.payments_total = row.net;
    return contracts::Result<contracts::SalesByCashierReportDto>::ok(r);
}
contracts::Result<contracts::InventoryLossReportDto> MockReportService::inventory_losses(const std::string& f, const std::string& t) {
    contracts::InventoryLossReportDto r; r.from_date = f; r.to_date = t;
    contracts::InventoryLossRowDto row; row.ingredient_id = "ing-2"; row.ingredient_name = "Leche entera"; row.base_unit = "ml";
    row.waste_quantity_base = 500; row.waste_estimated_cost = contracts::Money::from_major_minor(12, 50); row.has_known_cost = true;
    r.rows.push_back(row);
    r.total_waste_estimated_cost = row.waste_estimated_cost;
    return contracts::Result<contracts::InventoryLossReportDto>::ok(r);
}
contracts::Result<contracts::InventoryMovementsReportDto> MockReportService::inventory_movements(const std::string& f, const std::string& t, int) {
    contracts::InventoryMovementsReportDto r; r.from_date = f; r.to_date = t;
    r.rows.push_back({"2026-09-24 10:00:00", "Leche entera", "WASTE", -500, "ml", "Se derramó", "Cajero 01"});
    return contracts::Result<contracts::InventoryMovementsReportDto>::ok(r);
}
contracts::Result<contracts::PurchasesSummaryReportDto> MockReportService::purchases_summary(const std::string& f, const std::string& t) {
    contracts::PurchasesSummaryReportDto r; r.from_date = f; r.to_date = t;
    contracts::PurchasesSummaryRowDto row; row.ingredient_id = "ing-3"; row.ingredient_name = "Café de grano"; row.base_unit = "mg";
    row.purchases_count = 1; row.base_units_purchased = 1000000; row.total_cost = contracts::Money::from_major_minor(180, 0);
    r.rows.push_back(row); r.total_cost = row.total_cost;
    return contracts::Result<contracts::PurchasesSummaryReportDto>::ok(r);
}
contracts::Result<contracts::TaxReportDto> MockReportService::taxes_summary(const std::string& f, const std::string& t) {
    contracts::TaxReportDto r; r.from_date = f; r.to_date = t;
    return contracts::Result<contracts::TaxReportDto>::ok(r);
}

// ---------------------------------------------------------------------------------------------- B22 (simulados)
namespace {
const char* const kDemoOnly = "No está disponible en el modo de demostración";
contracts::OperationResult demo_write() { return contracts::OperationResult::fail(contracts::ErrorCode::InvalidState, kDemoOnly); }
template <typename T> contracts::Result<T> demo_fail() { return contracts::Result<T>::fail(contracts::ErrorCode::InvalidState, kDemoOnly); }
} // namespace

contracts::Result<contracts::FiscalDataDto> MockTaxService::get_fiscal_data() { return contracts::Result<contracts::FiscalDataDto>::ok({}); }
contracts::OperationResult MockTaxService::set_fiscal_data(const contracts::FiscalDataDto&) { return demo_write(); }
contracts::Result<std::vector<contracts::TaxDto>> MockTaxService::list_taxes(bool) {
    return contracts::Result<std::vector<contracts::TaxDto>>::ok({});
}
contracts::Result<contracts::TaxDto> MockTaxService::create_tax(const std::string&, std::int64_t) { return demo_fail<contracts::TaxDto>(); }
contracts::OperationResult MockTaxService::update_tax(const std::string&, const std::string&, std::int64_t) { return demo_write(); }
contracts::OperationResult MockTaxService::set_tax_active(const std::string&, bool) { return demo_write(); }
contracts::Result<contracts::TaxUsageDto> MockTaxService::get_tax_usage(const std::string&) {
    return contracts::Result<contracts::TaxUsageDto>::ok({});
}
contracts::Result<std::vector<contracts::CategoryTaxDto>> MockTaxService::list_category_taxes() {
    return contracts::Result<std::vector<contracts::CategoryTaxDto>>::ok({});
}
contracts::OperationResult MockTaxService::set_category_tax(const std::string&, const std::string&) { return demo_write(); }
contracts::Result<contracts::ProductTaxDto> MockTaxService::get_product_tax(const std::string& product_id) {
    contracts::ProductTaxDto dto; dto.product_id = product_id;
    return contracts::Result<contracts::ProductTaxDto>::ok(dto);
}
contracts::OperationResult MockTaxService::set_product_tax(const std::string&, const std::string&, const std::string&, const std::string&) {
    return demo_write();
}
contracts::Result<contracts::SurchargeTaxDto> MockTaxService::get_surcharge_tax() {
    return contracts::Result<contracts::SurchargeTaxDto>::ok({});
}
contracts::OperationResult MockTaxService::set_surcharge_tax(const contracts::SurchargeTaxDto&) { return demo_write(); }
contracts::Result<contracts::PriceTaxMode> MockTaxService::get_price_tax_mode() {
    return contracts::Result<contracts::PriceTaxMode>::ok(contracts::PriceTaxMode::Included);
}
contracts::Result<contracts::PriceModeExampleDto> MockTaxService::preview_price_tax_mode(contracts::PriceTaxMode) {
    return contracts::Result<contracts::PriceModeExampleDto>::ok({});
}
contracts::OperationResult MockTaxService::set_price_tax_mode(contracts::PriceTaxMode) { return demo_write(); }

contracts::Result<contracts::InvoiceDataDto> MockInvoiceDataService::get_sale_invoice_data(const std::string&) {
    return demo_fail<contracts::InvoiceDataDto>();
}
contracts::Result<contracts::InvoiceDataDto> MockInvoiceDataService::get_range_invoice_data(const std::string&, const std::string&) {
    return demo_fail<contracts::InvoiceDataDto>();
}
contracts::Result<contracts::InvoiceExportResultDto> MockInvoiceDataService::export_sale_invoice_data(
    const std::string&, contracts::InvoiceFormat, const std::string&, bool) { return demo_fail<contracts::InvoiceExportResultDto>(); }
contracts::Result<contracts::InvoiceExportResultDto> MockInvoiceDataService::export_range_invoice_data(
    const std::string&, const std::string&, contracts::InvoiceFormat, const std::string&, bool) {
    return demo_fail<contracts::InvoiceExportResultDto>();
}
contracts::Result<contracts::TicketDto> MockInvoiceDataService::get_sale_invoice_document(const std::string&) {
    return demo_fail<contracts::TicketDto>();
}
contracts::Result<contracts::InvoiceReceiverDto> MockInvoiceDataService::get_sale_receiver(const std::string&) {
    return demo_fail<contracts::InvoiceReceiverDto>();
}
contracts::OperationResult MockInvoiceDataService::set_sale_receiver(const std::string&, const contracts::InvoiceReceiverDto&) {
    return demo_write();
}
contracts::OperationResult MockInvoiceDataService::delete_sale_receiver(const std::string&) { return demo_write(); }

contracts::Result<contracts::ReportExportResultDto> MockReportService::export_report_csv(
    contracts::ReportKind, const std::string&, const std::string&, const std::string&, bool) {
    // El simulado no escribe archivos: solo sirve para desarrollar la interfaz.
    return contracts::Result<contracts::ReportExportResultDto>::fail(
        contracts::ErrorCode::InvalidInput, "La exportación no está disponible en el modo de demostración");
}

// --- MockBackupService ---

MockBackupService::MockBackupService() {
    status_.is_enabled = true;
    status_.last_backup_time = "2026-09-24 22:00:00";
    status_.last_status = "EXITOSA";
    status_.last_error = "";

    dev_config_.server_url = "https://backup.cafeteria-itch.edu.mx/api/v1";
    dev_config_.retention_days = "30";
    dev_config_.is_tls_enabled = true;
}

contracts::Result<contracts::BackupStatusDto> MockBackupService::get_status() {
    return contracts::Result<contracts::BackupStatusDto>::ok(status_);
}

contracts::OperationResult MockBackupService::trigger_local_backup(const std::string&) {
    return contracts::OperationResult::ok();
}

contracts::OperationResult MockBackupService::set_backup_enabled(bool enabled) {
    status_.is_enabled = enabled;
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::BackupVerificationDto> MockBackupService::verify_backup(const std::string&) {
    return contracts::Result<contracts::BackupVerificationDto>::fail(
        contracts::ErrorCode::InvalidState, "Servicio simulado: no verifica respaldos reales");
}

contracts::Result<contracts::RestoreResultDto> MockBackupService::restore_from_backup(const std::string&) {
    return contracts::Result<contracts::RestoreResultDto>::fail(
        contracts::ErrorCode::InvalidState, "Servicio simulado: no restaura datos reales");
}

contracts::Result<contracts::BackupServerConfigDto> MockBackupService::get_developer_server_config() {
    return contracts::Result<contracts::BackupServerConfigDto>::ok(dev_config_);
}

contracts::OperationResult MockBackupService::update_developer_server_config(const contracts::BackupServerConfigDto& config) {
    dev_config_ = config;
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::BackupRetentionPolicyDto> MockBackupService::get_retention_policy() {
    return contracts::Result<contracts::BackupRetentionPolicyDto>::ok(policy_);
}

contracts::OperationResult MockBackupService::set_retention_policy(const contracts::BackupRetentionPolicyDto& policy) {
    if (policy.keep_last < 1 || policy.keep_last > 1000 || policy.keep_days < 0 || policy.keep_days > 3650) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Política fuera de rango");
    }
    policy_ = policy;
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::BackupCleanupResultDto> MockBackupService::preview_backup_cleanup() {
    // Datos simulados: no hay archivos reales.
    contracts::BackupCleanupResultDto dto;
    dto.dry_run = true;
    contracts::BackupCleanupItemDto item;
    item.path = "backups/ejemplo_respaldo_antiguo.db";
    item.kind = "LOCAL";
    item.created_at = "2026-06-01 22:00:00";
    item.size_bytes = 1048576;
    dto.to_delete.push_back(item);
    dto.kept_count = 30;
    dto.bytes_freed = item.size_bytes;
    return contracts::Result<contracts::BackupCleanupResultDto>::ok(dto);
}

contracts::Result<contracts::BackupCleanupResultDto> MockBackupService::cleanup_old_backups() {
    contracts::BackupCleanupResultDto dto;
    dto.kept_count = 30;
    return contracts::Result<contracts::BackupCleanupResultDto>::ok(dto);
}

ServiceRegistry ServiceRegistry::create_mock_registry() {
    ServiceRegistry reg;
    reg.account_service = std::make_shared<MockAccountService>();
    reg.catalog_service = std::make_shared<MockCatalogService>();
    reg.cart_service = std::make_shared<MockCartService>();
    reg.sale_service = std::make_shared<MockSaleService>();
    reg.inventory_service = std::make_shared<MockInventoryService>();
    reg.shift_service = std::make_shared<MockShiftService>();
    reg.report_service = std::make_shared<MockReportService>();
    reg.backup_service = std::make_shared<MockBackupService>();
    reg.print_config_service = std::make_shared<MockPrintConfigService>();
    reg.update_service = std::make_shared<MockUpdateService>();
    reg.promotion_service = std::make_shared<MockPromotionService>();
    reg.refund_service = std::make_shared<MockRefundService>();
    reg.payment_settings_service = std::make_shared<MockPaymentSettingsService>();
    reg.import_service = std::make_shared<MockImportService>();
    reg.tax_service = std::make_shared<MockTaxService>();
    reg.invoice_data_service = std::make_shared<MockInvoiceDataService>();
    return reg;
}

// --- MockPromotionService ---

contracts::Result<std::vector<contracts::PromotionDto>> MockPromotionService::list_promotions(const contracts::PromotionFilterDto&) {
    return contracts::Result<std::vector<contracts::PromotionDto>>::ok(promotions_);
}
contracts::Result<contracts::PromotionDto> MockPromotionService::get_promotion(const std::string& promotion_id) {
    for (const auto& p : promotions_) if (p.id == promotion_id) return contracts::Result<contracts::PromotionDto>::ok(p);
    return contracts::Result<contracts::PromotionDto>::fail(contracts::ErrorCode::NotFound, "No se encontró la promoción.");
}
contracts::Result<contracts::PromotionDto> MockPromotionService::create_promotion(const contracts::CreatePromotionDto& in) {
    contracts::PromotionDto p;
    p.id = "promo-" + std::to_string(next_id_++);
    p.name = in.name;
    p.kind = in.kind;
    p.percent_basis_points = in.percent_basis_points;
    p.fixed_off = in.fixed_off;
    p.buy_qty = in.buy_qty;
    p.pay_qty = in.pay_qty;
    p.scope_kind = in.scope_kind;
    p.product_ids = in.product_ids;
    if (!in.category.empty()) p.categories.push_back(in.category);
    p.priority = in.priority;
    p.is_active = in.is_active;
    p.valid_from = in.valid_from;
    p.valid_to = in.valid_to;
    p.weekdays = in.weekdays;
    p.time_from = in.time_from;
    p.time_to = in.time_to;
    p.summary_text = in.kind == "NXM" ? "Lleva " + std::to_string(in.buy_qty) + " y paga " + std::to_string(in.pay_qty) : "Descuento";
    p.validity_text = "Siempre";
    p.is_valid_now = in.is_active;
    promotions_.push_back(p);
    return contracts::Result<contracts::PromotionDto>::ok(p);
}
contracts::Result<contracts::PromotionDto> MockPromotionService::update_promotion(const contracts::UpdatePromotionDto& in) {
    for (auto& p : promotions_) {
        if (p.id == in.promotion_id) {
            const std::string id = p.id;
            promotions_.erase(std::remove_if(promotions_.begin(), promotions_.end(), [&](const contracts::PromotionDto& q) { return q.id == id; }), promotions_.end());
            auto created = create_promotion(in.data);
            if (created.is_success()) promotions_.back().id = id;
            return created.is_success() ? get_promotion(id) : created;
        }
    }
    return contracts::Result<contracts::PromotionDto>::fail(contracts::ErrorCode::NotFound, "No se encontró la promoción.");
}
contracts::OperationResult MockPromotionService::set_promotion_active(const std::string& promotion_id, bool active) {
    for (auto& p : promotions_) if (p.id == promotion_id) { p.is_active = active; p.is_valid_now = active; return contracts::OperationResult::ok(); }
    return contracts::OperationResult::fail(contracts::ErrorCode::NotFound, "No se encontró la promoción.");
}
contracts::Result<std::vector<contracts::ComboDto>> MockPromotionService::list_combos(bool include_inactive) {
    std::vector<contracts::ComboDto> out;
    for (const auto& c : combos_) if (include_inactive || c.is_active) out.push_back(c);
    return contracts::Result<std::vector<contracts::ComboDto>>::ok(out);
}
contracts::Result<contracts::ComboDto> MockPromotionService::get_combo(const std::string& product_id) {
    for (const auto& c : combos_) if (c.product_id == product_id) return contracts::Result<contracts::ComboDto>::ok(c);
    return contracts::Result<contracts::ComboDto>::fail(contracts::ErrorCode::NotFound, "No se encontró el combo.");
}
contracts::Result<contracts::ComboDto> MockPromotionService::create_combo(const contracts::CreateComboDto& in) {
    contracts::ComboDto c;
    c.product_id = "combo-" + std::to_string(next_id_++);
    c.sku = in.sku;
    c.name = in.name;
    c.category = in.category;
    c.price = in.price;
    c.components = in.components;
    combos_.push_back(c);
    return contracts::Result<contracts::ComboDto>::ok(c);
}
contracts::Result<contracts::ComboDto> MockPromotionService::update_combo(const contracts::UpdateComboDto& in) {
    for (auto& c : combos_) {
        if (c.product_id == in.product_id) {
            c.name = in.name;
            c.category = in.category;
            c.price = in.price;
            c.components = in.components;
            return contracts::Result<contracts::ComboDto>::ok(c);
        }
    }
    return contracts::Result<contracts::ComboDto>::fail(contracts::ErrorCode::NotFound, "No se encontró el combo.");
}
contracts::Result<contracts::ComboCostingDto> MockPromotionService::get_combo_costing(const std::string& product_id) {
    contracts::ComboCostingDto dto;
    dto.product_id = product_id;
    return contracts::Result<contracts::ComboCostingDto>::ok(dto);
}

contracts::Result<contracts::UpdateStatusDto> MockUpdateService::get_update_status() {
    contracts::UpdateStatusDto dto;
    dto.state = "UP_TO_DATE";
    dto.installed_version = "0.0.0";
    return contracts::Result<contracts::UpdateStatusDto>::ok(dto);
}
contracts::OperationResult MockUpdateService::check_for_updates() { return contracts::OperationResult::ok(); }
contracts::OperationResult MockUpdateService::accept_update() {
    return contracts::OperationResult::fail(contracts::ErrorCode::InvalidState, "No hay ninguna actualización disponible para aceptar.");
}
contracts::OperationResult MockUpdateService::decline_update() { return contracts::OperationResult::ok(); }
contracts::OperationResult MockUpdateService::cancel_download() { return contracts::OperationResult::ok(); }
contracts::OperationResult MockUpdateService::use_update_from_files(const std::string&, const std::string&, const std::string&) {
    return contracts::OperationResult::fail(contracts::ErrorCode::InvalidState, "Servicio simulado: no hay actualizaciones.");
}
contracts::Result<contracts::UpdateFromFilesResultDto> MockUpdateService::apply_update_from_files(const std::string&, const std::string&, const std::string&) {
    contracts::UpdateFromFilesResultDto dto;
    dto.reason = "NOT_CONFIGURED";
    dto.message = "Servicio simulado: no hay actualizaciones.";
    return contracts::Result<contracts::UpdateFromFilesResultDto>::ok(dto);
}
contracts::OperationResult MockUpdateService::postpone_install_this_session() { return contracts::OperationResult::ok(); }
contracts::Result<contracts::UpdateInstallResultDto> MockUpdateService::get_last_install_result() {
    return contracts::Result<contracts::UpdateInstallResultDto>::ok(contracts::UpdateInstallResultDto{});
}
contracts::OperationResult MockUpdateService::acknowledge_install_result() { return contracts::OperationResult::ok(); }

ServiceRegistry ServiceRegistry::create_sqlite_registry(storage::SqliteDatabase& db,
                                                          const std::string& config_dir,
                                                          const std::string& migrations_dir,
                                                          const std::string& app_version,
                                                          bool is_portable) {
    ServiceRegistry reg;
    auto account_svc = std::make_shared<SqliteAccountService>(db);
    reg.account_service = account_svc;
    auto catalog_svc = std::make_shared<SqliteCatalogService>(db, account_svc);
    reg.catalog_service = catalog_svc;
    reg.inventory_service = std::make_shared<SqliteInventoryService>(db, account_svc);
    auto shift_svc = std::make_shared<SqliteShiftService>(db, account_svc);
    reg.shift_service = shift_svc;
    auto cart_svc = std::make_shared<SqliteCartService>(db, account_svc, catalog_svc);
    reg.cart_service = cart_svc;
    // B21: solo el servicio de carrito recibe la interfaz interna de autorización.
    cart_svc->set_discount_authorizer(account_svc);
    auto sale_svc = std::make_shared<SqliteSaleService>(db, account_svc, cart_svc, shift_svc);
    reg.sale_service = sale_svc;
    reg.refund_service = std::make_shared<SqliteRefundService>(db, account_svc);
    reg.payment_settings_service = std::make_shared<SqlitePaymentSettingsService>(db, account_svc);
    reg.tax_service = std::make_shared<SqliteTaxService>(db, account_svc);
    reg.invoice_data_service = std::make_shared<SqliteInvoiceDataService>(db, account_svc);
    // Tras restaurar, el estado en memoria derivado de la base se invalida.
    std::weak_ptr<SqliteSaleService> weak_sale = sale_svc;
    auto backup_svc = std::make_shared<SqliteBackupService>(
        db, account_svc, config_dir, migrations_dir,
        [weak_sale]() { if (auto s = weak_sale.lock()) s->invalidate_session_state(); });
    reg.backup_service = backup_svc;
    // B20: la importación crea su copia previa por la interfaz interna del servicio de respaldos.
    reg.import_service = std::make_shared<SqliteImportService>(db, account_svc, backup_svc);
    // Respaldo automático: tras confirmar un cierre de turno (acción del sistema, sin backup.manage).
    // Nunca bloquea ni revierte el cierre: el servicio solo arranca su hilo y vuelve.
    std::weak_ptr<SqliteBackupService> weak_backup = backup_svc;
    shift_svc->set_after_close_hook([weak_backup](const std::string& shift_id, const std::string& user_id) {
        if (auto b = weak_backup.lock()) b->on_shift_closed(shift_id, user_id);
    });
    reg.report_service = std::make_shared<SqliteReportService>(db, account_svc);
    reg.print_config_service = std::make_shared<SqlitePrintConfigService>(db, account_svc, config_dir);
    {
        UpdateServiceOptions update_options;
        update_options.data_dir = config_dir;
        update_options.installed_version = app_version;
        update_options.is_portable = is_portable;
        update_options.keys = configured_update_keys();  // vacío hasta que el usuario pegue su clave pública
        reg.update_service = std::make_shared<SqliteUpdateService>(db, account_svc, std::move(update_options));
    }
    reg.promotion_service = std::make_shared<SqlitePromotionService>(db, account_svc, catalog_svc);
    return reg;
}

// --------------------------------------------------------------------------------------------------- B20 (simulado)

contracts::Result<std::string> MockImportService::get_template(contracts::ImportKind kind) {
    return contracts::Result<std::string>::ok(importing::template_text(kind));
}

contracts::Result<contracts::ImportPreviewDto> MockImportService::validate_batch(const contracts::ImportBatchDto& batch) {
    using R = contracts::Result<contracts::ImportPreviewDto>;
    if (batch.empty()) return R::fail(contracts::ErrorCode::InvalidInput, "Elige al menos un archivo para revisar.");
    return R::ok(importing::build_preview(importing::parse_batch(batch)));
}

contracts::Result<contracts::ImportResultDto> MockImportService::import_batch(const contracts::ImportBatchDto& batch) {
    using R = contracts::Result<contracts::ImportResultDto>;
    auto preview = validate_batch(batch);
    if (!preview.is_success()) return R::fail(preview.error_code(), preview.error_message());
    if (!preview.value().can_import()) {
        return R::fail(contracts::ErrorCode::InvalidInput, "Los archivos tienen errores; no se importó nada. Revísalos con «Validar».");
    }
    contracts::ImportResultDto result;
    const auto parsed = importing::parse_batch(batch);
    result.ingredients_created = parsed.ingredients.records.size();
    result.products_created = parsed.products.records.size();
    result.recipe_lines = parsed.recipes.records.size();
    result.taxes_unchanged = parsed.product_taxes.records.size();
    return R::ok(result);
}

} // namespace app::services
