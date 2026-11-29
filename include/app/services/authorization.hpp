#ifndef APP_SERVICES_AUTHORIZATION_HPP
#define APP_SERVICES_AUTHORIZATION_HPP

#include <string>
#include "app/contracts/result.hpp"

namespace app::services {

// B21: interfaz INTERNA entre servicios (la interfaz gráfica no la incluye ni la recibe; solo la recibe el servicio de
// carrito). Verifica las credenciales de otra cuenta para autorizar un descuento SIN cambiar la sesión activa.
struct AuthorizerInfo {
    std::string user_id;
    std::string display_name;
};

class IDiscountAuthorizer {
public:
    virtual ~IDiscountAuthorizer() = default;
    // Contraseña verificada como en el inicio de sesión (hash, señuelo y mismo tiempo exista o no la cuenta), con un
    // contador de intentos PROPIO de las autorizaciones (no toca el del inicio de sesión). Una cuenta bloqueada para
    // iniciar sesión también se rechaza. La cuenta debe estar activa y tener pos.manual_discount. Cada fallo y cada
    // bloqueo quedan en la bitácora, sin la contraseña.
    virtual contracts::Result<AuthorizerInfo> authorize_discount(const std::string& username, const std::string& password) = 0;
};

} // namespace app::services

#endif // APP_SERVICES_AUTHORIZATION_HPP
