#include <zmq.hpp>
#include <iostream>
#include <string>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

// comunicacion con PC2
// con localhost (PC3) para extraer datos de la BD principal
const std::string IP_PC2 = "10.177.102.19"; 
const std::string REQ_ANALITICA = "tcp://" + IP_PC2 + ":5560";
const std::string REQ_CONSULTAS_BD = "tcp://127.0.0.1:5561";

// Generación de timestamp legible
std::string obtener_timestamp() {
    auto ahora = std::chrono::system_clock::now();
    std::time_t tiempo = std::chrono::system_clock::to_time_t(ahora);
    std::tm tm_local = *std::localtime(&tiempo);

    std::ostringstream oss;
    oss << std::put_time(&tm_local, "%Y-%m-%dT%H:%M:%S");
    return oss.str();
}

// Tiempo de máquina exacto para poder calcular latencias 
long long obtener_milisegundos() {
    auto ahora = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(ahora.time_since_epoch());
    return ms.count();
}

//  para menús interactivos
std::string pedir_frente() {
    int opcion;
    std::cout << "Frente del semaforo:" << std::endl;
    std::cout << "1. Calle" << std::endl;
    std::cout << "2. Carrera" << std::endl;
    std::cout << "Opcion: ";
    std::cin >> opcion;

    if (opcion == 1) {
        return "_CALLE";
    }
    return "_CARRERA";
}

// extraer datos del JSON previene crasheos si un sensor no envió un dato o si viene null
std::string texto_campo(const json& item, const std::string& campo, const std::string& valor_defecto = "-") {
    if (!item.contains(campo) || item[campo].is_null()) {
        return valor_defecto;
    }

    if (item[campo].is_string()) {
        return item[campo].get<std::string>();
    }

    if (item[campo].is_number_integer()) {
        return std::to_string(item[campo].get<int>());
    }

    if (item[campo].is_number_float()) {
        return std::to_string(item[campo].get<double>());
    }

    if (item[campo].is_boolean()) {
        return item[campo].get<bool>() ? "true" : "false";
    }

    return item[campo].dump();
}

std::string frente_bonito(const std::string& frente) {
    if (frente == "_CALLE") return "Calle";
    if (frente == "_CARRERA") return "Carrera";
    return frente;
}

// visual para que los JSON se vean bonitos en consola
void imprimir_registro_bonito(const json& item, int numero) {
    std::string tipo_evento = texto_campo(item, "tipo_evento", texto_campo(item, "tipo_sensor", "SIN_TIPO"));
    std::string interseccion = texto_campo(item, "interseccion");
    std::string frente = frente_bonito(texto_campo(item, "frente"));
    std::string estado = texto_campo(item, "estado", "-");
    std::string timestamp = texto_campo(item, "timestamp", texto_campo(item, "timestamp_analitica", "-"));

    std::cout << "\n========================================" << std::endl;
    std::cout << "REGISTRO #" << numero << std::endl;
    std::cout << "========================================" << std::endl;

    std::cout << "Tipo de evento : " << tipo_evento << std::endl;
    std::cout << "Interseccion   : " << interseccion << std::endl;
    std::cout << "Frente         : " << frente << std::endl;

    if (estado != "-") {
        std::cout << "Estado         : " << estado << std::endl;
    }

    if (item.contains("tipo_sensor")) {
        std::cout << "Sensor         : " << texto_campo(item, "tipo_sensor") << std::endl;
        std::cout << "ID sensor      : " << texto_campo(item, "sensor_id") << std::endl;
    }

    if (item.contains("Q") || item.contains("V") || item.contains("Vp") || item.contains("D")) {
        std::cout << "\nDatos de trafico:" << std::endl;
        if (item.contains("Q")) std::cout << "  - Q  / Cola vehicular       : " << texto_campo(item, "Q") << " vehiculos" << std::endl;
        if (item.contains("V")) std::cout << "  - V  / Conteo vehicular     : " << texto_campo(item, "V") << " vehiculos" << std::endl;
        if (item.contains("Vp")) std::cout << "  - Vp / Velocidad promedio   : " << texto_campo(item, "Vp") << " km/h" << std::endl;
        if (item.contains("D")) std::cout << "  - D  / Densidad             : " << texto_campo(item, "D") << " veh/km" << std::endl;
    }

    if (item.contains("tiempo")) {
        std::cout << "\nDecision del sistema:" << std::endl;
        std::cout << "  - Tiempo asignado al semaforo: " << texto_campo(item, "tiempo") << " segundos" << std::endl;
    }

    if (item.contains("motivo")) {
        std::cout << "  - Motivo: " << texto_campo(item, "motivo") << std::endl;
    }

    if (item.contains("origen")) {
        std::cout << "Origen         : " << texto_campo(item, "origen") << std::endl;
    }

    std::cout << "Timestamp      : " << timestamp << std::endl;

    if (item.contains("id_evento")) {
        std::cout << "ID evento      : " << texto_campo(item, "id_evento") << std::endl;
    }
}

void imprimir_resultados(const json& respuesta) {
    std::cout << "\n========== RESPUESTA DE LA CONSULTA ==========" << std::endl;
    std::cout << "Estado: " << respuesta.value("estado", "SIN_ESTADO") << std::endl;

    if (respuesta.contains("mensaje")) {
        std::cout << "Mensaje: " << texto_campo(respuesta, "mensaje") << std::endl;
    }

    if (respuesta.contains("cantidad")) {
        std::cout << "Cantidad de registros: " << texto_campo(respuesta, "cantidad") << std::endl;
    }

    if (!respuesta.contains("resultados")) {
        std::cout << "==============================================\n" << std::endl;
        return;
    }

    // Extraemos la cantidad  de registros para que la Opción 8 no imprima "No se encontraron
    //registros" cuando oculta los resultados
    int cantidad_encontrada = respuesta.value("cantidad", 0);

    if (cantidad_encontrada == 0) {
        std::cout << "No se encontraron registros para esta consulta." << std::endl;
    } else if (!respuesta["resultados"].empty()) {
        for (auto& reg : respuesta["resultados"]) {
            std::cout << reg << std::endl;
        }
    }
    
    int numero = 1;

    // Iteramos e imprimimos cada registro histórico devuelto por PC3
    for (const auto& item_original : respuesta["resultados"]) {
        try {
            json item;
            if (item_original.is_string()) {
                item = json::parse(item_original.get<std::string>());
            } else {
                item = item_original;
            }
            imprimir_registro_bonito(item, numero);
            numero++;
        } catch (const std::exception& e) {
            std::cout << "\n----------------------------------------" << std::endl;
            std::cout << "No se pudo formatear este registro." << std::endl;
            std::cout << "Contenido original: " << item_original << std::endl;
            std::cout << "Error: " << e.what() << std::endl;
        }
    }

    std::cout << "\n==============================================\n" << std::endl;
}

// Ejecuta llamadas síncronas hacia la BD para lectura consistente
json enviar_consulta_bd(zmq::socket_t& socket_consultas, const json& consulta) {
    auto enviado = socket_consultas.send(zmq::buffer(consulta.dump()), zmq::send_flags::none);

    if (!enviado) {
        return {{"estado", "ERROR"}, {"mensaje", "No se pudo enviar la consulta a la BD"}};
    }

    zmq::message_t respuesta_msg;
    auto recibido = socket_consultas.recv(respuesta_msg, zmq::recv_flags::none);

    if (!recibido) {
        return {{"estado", "ERROR"}, {"mensaje", "No se recibio respuesta de la BD"}};
    }

    return json::parse(respuesta_msg.to_string());
}

// Inyecta comandos a analítica en PC2
json enviar_orden_analitica(zmq::socket_t& socket_analitica, const json& orden) {
    auto enviado = socket_analitica.send(zmq::buffer(orden.dump()), zmq::send_flags::none);

    if (!enviado) {
        return {{"estado", "ERROR"}, {"mensaje", "No se pudo enviar la orden a analitica"}};
    }

    zmq::message_t respuesta_msg;
    auto recibido = socket_analitica.recv(respuesta_msg, zmq::recv_flags::none);

    if (!recibido) {
        return {{"estado", "ERROR"}, {"mensaje", "No se recibio respuesta de analitica"}};
    }

    return json::parse(respuesta_msg.to_string());
}

int main() {
    zmq::context_t context(1);

    // Conectamos los sockets REQ 
    zmq::socket_t socket_analitica(context, ZMQ_REQ);
    socket_analitica.connect(REQ_ANALITICA);

    zmq::socket_t socket_consultas(context, ZMQ_REQ);
    socket_consultas.connect(REQ_CONSULTAS_BD);

    std::cout << "[PC3] Servicio de Monitoreo y Consulta iniciado." << std::endl;
    std::cout << "[PC3] Consultas BD: " << REQ_CONSULTAS_BD << std::endl;
    std::cout << "[PC3] Ordenes a Analitica: " << REQ_ANALITICA << std::endl;

    while (true) {
        int opcion;

        std::cout << "\n========== MENU OPERADOR ==========" << std::endl;
        std::cout << "1. Consultar ultimos registros" << std::endl;
        std::cout << "2. Consultar por interseccion" << std::endl;
        std::cout << "3. Consultar congestiones historicas" << std::endl;
        std::cout << "4. Consultar priorizaciones historicas" << std::endl;
        std::cout << "5. Consultar por rango de tiempo" << std::endl;
        std::cout << "6. Priorizar via por ambulancia / ola verde" << std::endl;
        std::cout << "7. Activar congestion simulada" << std::endl;
        std::cout << "8. Contar registros almacenados en una ventana de 2 minutos" << std::endl;
        std::cout << "9. Salir" << std::endl;
        std::cout << "Opcion: ";
        std::cin >> opcion;

        try {
            if (opcion == 1) {
                int limite;
                std::cout << "Cuantos registros quiere ver?: ";
                std::cin >> limite;

                json consulta;
                consulta["tipo"] = "ULTIMOS";
                consulta["limite"] = limite;
                imprimir_resultados(enviar_consulta_bd(socket_consultas, consulta));
            } else if (opcion == 2) {
                std::string interseccion;
                std::cout << "Interseccion. Ejemplo INT_A1: ";
                std::cin >> interseccion;

                json consulta;
                consulta["tipo"] = "INTERSECCION";
                consulta["interseccion"] = interseccion;
                consulta["limite"] = 20;
                imprimir_resultados(enviar_consulta_bd(socket_consultas, consulta));
            } else if (opcion == 3) {
                json consulta;
                consulta["tipo"] = "CONGESTIONES";
                consulta["limite"] = 20;
                imprimir_resultados(enviar_consulta_bd(socket_consultas, consulta));
            } else if (opcion == 4) {
                json consulta;
                consulta["tipo"] = "PRIORIZACIONES";
                consulta["limite"] = 20;
                imprimir_resultados(enviar_consulta_bd(socket_consultas, consulta));
            } else if (opcion == 5) {
                std::string desde;
                std::string hasta;

                std::cout << "Desde. Formato YYYY-MM-DDTHH:MM:SS: ";
                std::cin >> desde;
                std::cout << "Hasta. Formato YYYY-MM-DDTHH:MM:SS: ";
                std::cin >> hasta;

                json consulta;
                consulta["tipo"] = "RANGO";
                consulta["desde"] = desde;
                consulta["hasta"] = hasta;
                consulta["limite"] = 50;
                imprimir_resultados(enviar_consulta_bd(socket_consultas, consulta));
            } else if (opcion == 6) {
                std::string interseccion;
                std::cout << "Interseccion a priorizar. Ejemplo INT_A1: ";
                std::cin >> interseccion;

                std::string frente = pedir_frente();

                // Construimos la orden manual, adjuntamos el tiempo en milisegundos 
                // para que semáforos pueda restar y sacar la métrica de latencia
                json orden;
                orden["tipo"] = "PRIORIZAR";
                orden["interseccion"] = interseccion;
                orden["frente"] = frente;
                orden["timestamp"] = obtener_timestamp();
                orden["tiempo_solicitud_ms"] = obtener_milisegundos();

                imprimir_resultados(enviar_orden_analitica(socket_analitica, orden));
            } else if (opcion == 7) {
                std::string interseccion;
                std::cout << "Interseccion con congestion simulada. Ejemplo INT_A1: ";
                std::cin >> interseccion;

                std::string frente = pedir_frente();

                json orden;
                orden["tipo"] = "ACTIVAR_CONGESTION";
                orden["interseccion"] = interseccion;
                orden["frente"] = frente;
                orden["timestamp"] = obtener_timestamp();
                orden["tiempo_solicitud_ms"] = obtener_milisegundos();

                imprimir_resultados(enviar_orden_analitica(socket_analitica, orden));
            } else if (opcion == 8) {
                std::string desde;
                std::string hasta;

                std::cout << "Inicio de la ventana de 2 minutos. Formato YYYY-MM-DDTHH:MM:SS: ";
                std::cin >> desde;
                std::cout << "Fin de la ventana de 2 minutos. Formato YYYY-MM-DDTHH:MM:SS: ";
                std::cin >> hasta;

                //la 'solo_contar' para que la BD no devuelva arreglos gigantes 
                json consulta;
                consulta["tipo"] = "CONTAR_RANGO";
                consulta["desde"] = desde;
                consulta["hasta"] = hasta;
                consulta["solo_contar"] = true;

                std::cout << "[METRICA] Registros almacenados en BD durante la ventana indicada:" << std::endl;
                imprimir_resultados(enviar_consulta_bd(socket_consultas, consulta));
            } else if (opcion == 9) {
                std::cout << "Saliendo del monitor." << std::endl;
                break;
            } else {
                std::cout << "Opcion no valida." << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "[MONITOREO] Error: " << e.what() << std::endl;
        }
    }

    return 0;
}