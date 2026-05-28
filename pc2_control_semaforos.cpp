#include <zmq.hpp>
#include <iostream>
#include <string>
#include <map>
#include <chrono>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

// mantiene el estado actual de las luces de cada intersección
struct EstadoInterseccion {
    std::string semaforo_calle = "ROJO";
    std::string semaforo_carrera = "VERDE";
};

// Captura el tiempo de la máquina en milisegundos para calcular la latencia de respuesta
long long obtener_milisegundos() {
    auto ahora = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(ahora.time_since_epoch());
    return ms.count();
}


std::string limpiar_frente(const std::string& frente) {
    if (frente == "_CALLE") return "CALLE";
    if (frente == "_CARRERA") return "CARRERA";
    return frente;
}

// mira que nunca haya dos luces verdes cruzadas
void aplicar_verde(EstadoInterseccion& estado, const std::string& frente) {
    if (frente == "_CALLE") {
        estado.semaforo_calle = "VERDE";
        estado.semaforo_carrera = "ROJO";
    } else {
        estado.semaforo_calle = "ROJO";
        estado.semaforo_carrera = "VERDE";
    }
}

int main() {
    zmq::context_t context(1);

    //recibir las decisiones desde pc2_analitica
    zmq::socket_t pull_comandos(context, ZMQ_PULL);
    pull_comandos.bind("tcp://127.0.0.1:5559");

    // rastrear el estado individual de cada intersección 
    std::map<std::string, EstadoInterseccion> estado_semaforos;

    std::cout << "[PC2] Servicio de Control de Semaforos iniciado." << std::endl;
    std::cout << "[PC2] Cada interseccion tiene semaforo de CALLE y CARRERA." << std::endl;

    while (true) {
        zmq::message_t mensaje;

        if (!pull_comandos.recv(mensaje, zmq::recv_flags::none)) {
            continue;
        }

        try {
            // Decodificamos la instrucción 
            json comando = json::parse(mensaje.to_string());

            std::string interseccion = comando["interseccion"];
            std::string frente = comando["frente"];
            std::string estado = comando["estado"];
            int tiempo = comando["tiempo"];
            std::string motivo = comando.value("motivo", "Sin motivo registrado");

            // obtenemos la intersección y le aplicamos el cambio de luces
            EstadoInterseccion& estado_actual = estado_semaforos[interseccion];
            aplicar_verde(estado_actual, frente);

            // Imprimimos la acción
            if (estado == "NORMAL") {
                std::cout << "[SEMAFORO NORMAL] " << interseccion
                          << " -> VERDE para " << limpiar_frente(frente)
                          << " por " << tiempo << " segundos." << std::endl;
            } else if (estado == "CONGESTION") {
                std::cout << ">> [SEMAFORO CONGESTION] " << interseccion
                          << " -> extendiendo VERDE para " << limpiar_frente(frente)
                          << " por " << tiempo << " segundos." << std::endl;
            } else if (estado == "PRIORIZACION") {
                // Ola verde
                std::cout << ">> [SEMAFORO PRIORIDAD] " << interseccion
                          << " -> prioridad VERDE para " << limpiar_frente(frente)
                          << " por " << tiempo << " segundos." << std::endl;
            } else if (estado == "OBSERVACION") {
                std::cout << "[SEMAFORO OBSERVACION] " << interseccion
                          << " -> VERDE para " << limpiar_frente(frente)
                          << " por " << tiempo << " segundos." << std::endl;
            }

            // miramos que los semáforos opuestos están coordinados
            std::cout << "   Estado actual " << interseccion
                      << ": CALLE=" << estado_actual.semaforo_calle
                      << ", CARRERA=" << estado_actual.semaforo_carrera << std::endl;
            std::cout << "   Motivo: " << motivo << std::endl;

          
            // Si la orden viene de un operador humano, calculamos cuánto tardó el sistema en enrutar el mensaje desde el monitor hasta encender el semáforo.
            if (comando.contains("origen") && comando["origen"] == "OPERADOR" && comando.contains("tiempo_solicitud_ms")) {
                long long inicio = comando["tiempo_solicitud_ms"];
                long long fin = obtener_milisegundos();
                std::cout << "[METRICA] tiempo_usuario_a_cambio_semaforo_ms="
                          << (fin - inicio) << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "[SEMAFOROS] Error procesando comando: " << e.what() << std::endl;
        }
    }

    return 0;
}