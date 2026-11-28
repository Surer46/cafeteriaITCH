#ifndef APP_SERVICES_SAFETY_BACKUP_HPP
#define APP_SERVICES_SAFETY_BACKUP_HPP

#include <string>
#include "app/contracts/result.hpp"

namespace app::services {

// B20: interfaz INTERNA entre servicios (la interfaz gráfica no la incluye ni la recibe). Permite a un servicio que ya
// comprobó sus propios permisos (por ejemplo la importación) crear una copia consistente antes de escribir, sin pedir
// backup.manage a quien opera. El archivo (pre_importacion_<fecha>.db, en data_dir/backups) se registra con el tipo
// PRE_IMPORT: entra en la limpieza de B6 con la misma política, contado aparte de los respaldos manuales.
class ISafetyBackup {
public:
    virtual ~ISafetyBackup() = default;
    // Devuelve la ruta (UTF-8) de la copia verificada; error si no se pudo crear.
    virtual contracts::Result<std::string> create_pre_import_backup() = 0;
};

} // namespace app::services

#endif // APP_SERVICES_SAFETY_BACKUP_HPP
