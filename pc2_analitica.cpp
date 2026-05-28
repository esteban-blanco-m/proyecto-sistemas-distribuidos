#include <zmq.hpp>
#include <iostream>
#include <string>
#include <map>
#include <thread>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <nlohmann/json.hpp>

using json = nlohmann::json;


const std::string IP_PC1 = "10.177.102.147";
const std::string IP_PC2 = "10.177.102.19"; 
const std::string IP_PC3 = "10.177.102.11";

// los endpoints de ZeroMQ 
const std::string SUB_BROKER = "tcp://" + IP_PC1 + ":5556";
const std::string PUSH_BD_PRINCIPAL = "tcp://" + IP_PC3 + ":5557";
const std::string PUSH_BD_REPLICA = "tcp://127.0.0.1:5558";
const std::string PUSH_SEMAFOROS = "tcp://127.0.0.1:5559";
const std::string REP_OPERADOR = "tcp://" + IP_PC2 + ":5560";

// Estructura en memoria para ir acumulando los valores de los sensores por via
struct DatosTrafico {
    int Q = 0;       
    int V = 0;       
    int Vp = 0;      
    int D = 0;       

    // Bools para saber cuándo tenemos la info de todos los sensores
    bool tiene_camara = false;
    bool tiene_espira = false;
    bool tiene_gps = false;
};

// Genera marca de tiempo legible para el operador y reportes
std::string obtener_timestamp() {
    auto ahora = std::chrono::system_clock::now();
    std::time_t tiempo = std::chrono::system_clock::to_time_t(ahora);
    std::tm tm_local = *std::localtime(&tiempo);

    std::ostringstream oss;
    oss << std::put_time(&tm_local, "%Y-%m-%dT%H:%M:%S");
    return oss.str();
}

// Extrae el tiempo de máquina para evitar colisiones de IDs en milisegundos idénticos
long long obtener_milisegundos() {
    auto ahora = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(ahora.time_since_epoch());
    return ms.count();
}

// Reemplaza caracteres problematicos para poder usar el id como llave primaria
std::string limpiar_para_id(std::string texto) {
    for (char& c : texto) {
        if (c == ':' || c == '-' || c == 'T' || c == ' ' || c == '.') {
            c = '_';
        }
    }
    return texto;
}

// Icreamos un ID único desde el origen 
// Garantiza que la BD Principal y la replica guarden exactamente la misma llave
void asegurar_id_evento(json& registro) {
    if (registro.contains("id_evento")) {
        return;
    }

    std::string tipo = registro.value("tipo_evento", registro.value("tipo_sensor", "EVENTO"));
    std::string interseccion = registro.value("interseccion", "SIN_INTER");
    std::string frente = registro.value("frente", "SIN_FRENTE");
    std::string timestamp = registro.value("timestamp", obtener_timestamp());
    std::string sensor_id = registro.value("sensor_id", registro.value("origen", "SIN_ORIGEN"));
    
    // ponemos los milisegundos al ID para que eventos concurrentes no se sobreescriban
    std::string timestamp_ms = obtener_timestamp() + "_" + std::to_string(obtener_milisegundos());
    registro["id_evento"] = tipo + "_" + interseccion + frente + "_" + sensor_id + "_" + limpiar_para_id(timestamp_ms);
}

// creamos la llave del diccionario para agrupar datos (ej. "INT_A1CALLE")
std::string construir_llave(const std::string& interseccion, const std::string& frente) {
    return interseccion + frente;
}

// Verifica si ya llegaron los datos de los 3 tipos de sensores para esa vía
bool datos_completos(const DatosTrafico& datos) {
    return datos.tiene_camara && datos.tiene_espira && datos.tiene_gps;
}

// decide el estado del semáforo basado en los datos
json evaluar_reglas(const std::string& interseccion, const std::string& frente, const DatosTrafico& datos) {
    json resultado;
    resultado["interseccion"] = interseccion;
    resultado["frente"] = frente;
    resultado["Q"] = datos.Q;
    resultado["V"] = datos.V;
    resultado["Vp"] = datos.Vp;
    resultado["D"] = datos.D;
    resultado["timestamp"] = obtener_timestamp();
    resultado["tipo_evento"] = "ANALISIS_SENSOR";

  

    if (datos.Q < 5 && datos.Vp > 35 && datos.D < 20) {
        resultado["estado"] = "NORMAL";
        resultado["tiempo"] = 15;
        resultado["motivo"] = "Q bajo, velocidad alta y densidad baja";
    } else if (datos.Q >= 15 && datos.Vp <= 10 && datos.D >= 40 && datos.V >= 18) {
        resultado["estado"] = "CONGESTION";
        resultado["tiempo"] = 30;
        resultado["motivo"] = "Cola alta, velocidad baja, densidad alta o conteo vehicular alto";
    } else {
        resultado["estado"] = "OBSERVACION";
        resultado["tiempo"] = 20;
        resultado["motivo"] = "Condicion intermedia de trafico";
    }

    return resultado;
}

// enviar el mismo JSON a ambas bases de datos
void enviar_a_bases(zmq::socket_t& push_principal, zmq::socket_t& push_replica, json registro) {
    asegurar_id_evento(registro);
    std::string texto = registro.dump();

    // none a la principal para que no se pierdan datos en la red
    push_principal.send(zmq::buffer(texto), zmq::send_flags::none);
    
    // dontwait a la réplica porque es local y no requiere bloqueo
    push_replica.send(zmq::buffer(texto), zmq::send_flags::dontwait);
}

// Envía la orden final al semáforo
void enviar_a_semaforos(zmq::socket_t& push_semaforos, const json& comando) {
    push_semaforos.send(zmq::buffer(comando.dump()), zmq::send_flags::dontwait);
}

// Hilo secundario para peticiones directas del operador
void atender_operador() {
    zmq::context_t context(1);

    zmq::socket_t rep(context, ZMQ_REP);
    rep.bind(REP_OPERADOR);

    // Conexiones de salida para el operador
    zmq::socket_t push_principal(context, ZMQ_PUSH);
    push_principal.connect(PUSH_BD_PRINCIPAL);

    zmq::socket_t push_replica(context, ZMQ_PUSH);
    push_replica.connect(PUSH_BD_REPLICA);

    zmq::socket_t push_semaforos(context, ZMQ_PUSH);
    push_semaforos.connect(PUSH_SEMAFOROS);

    std::cout << "[PC2 ANALITICA] Esperando ordenes del operador en " << REP_OPERADOR << std::endl;

    while (true) {
        zmq::message_t solicitud;
        if (!rep.recv(solicitud, zmq::recv_flags::none)) {
            continue;
        }

        try {
            json orden = json::parse(solicitud.to_string());
            std::string tipo = orden["tipo"];
            std::string interseccion = orden["interseccion"];
            std::string frente = orden["frente"];

            //JSON del comando que va al semáforo
            json comando;
            comando["interseccion"] = interseccion;
            comando["frente"] = frente;
            comando["timestamp"] = obtener_timestamp();
            comando["origen"] = "OPERADOR";

            //JSON del registro histórico que va a las BDs
            json registro;
            registro["interseccion"] = interseccion;
            registro["frente"] = frente;
            registro["timestamp"] = comando["timestamp"];
            registro["origen"] = "OPERADOR";

            // métrica de tiempo si el monitor la envió para calcular latencia
            if (orden.contains("tiempo_solicitud_ms")) {
                comando["tiempo_solicitud_ms"] = orden["tiempo_solicitud_ms"];
                registro["tiempo_solicitud_ms"] = orden["tiempo_solicitud_ms"];
            }

            //Ola Verde
            if (tipo == "PRIORIZAR") {
                comando["estado"] = "PRIORIZACION";
                comando["tiempo"] = 45;
                comando["motivo"] = "Prioridad solicitada por operador";

                registro["tipo_evento"] = "PRIORIZACION";
                registro["estado"] = "PRIORIZACION";
                registro["motivo"] = "Prioridad solicitada por operador";

                std::cout << "[PC2 ANALITICA] Operador solicita prioridad en "
                          << interseccion << frente << std::endl;
            
            // simulación de congestión
            } else if (tipo == "ACTIVAR_CONGESTION") {
                comando["estado"] = "CONGESTION";
                comando["tiempo"] = 30;
                comando["motivo"] = "Congestion simulada activada por operador";

                registro["tipo_evento"] = "CONGESTION_OPERADOR";
                registro["estado"] = "CONGESTION";
                
                // Forzamos valores
                registro["Q"] = 25;
                registro["V"] = 25;
                registro["Vp"] = 8;
                registro["D"] = 50;
                registro["motivo"] = "Congestion simulada activada por operador";

                std::cout << "[PC2 ANALITICA] Operador activa congestion en "
                          << interseccion << frente << std::endl;
            } else {
                json respuesta_error;
                respuesta_error["estado"] = "ERROR";
                respuesta_error["mensaje"] = "Tipo de orden no reconocido";
                rep.send(zmq::buffer(respuesta_error.dump()), zmq::send_flags::none);
                continue;
            }

            // orden procesada a bases y semaforo
            enviar_a_bases(push_principal, push_replica, registro);
            enviar_a_semaforos(push_semaforos, comando);

            // Confirmamos al operador y enrutamos la solicitud
            json respuesta;
            respuesta["estado"] = "OK";
            respuesta["mensaje"] = "Orden recibida por analitica y enviada a semaforos";
            respuesta["timestamp_respuesta_ms"] = obtener_milisegundos();
            rep.send(zmq::buffer(respuesta.dump()), zmq::send_flags::none);
        } catch (const std::exception& e) {
            json respuesta;
            respuesta["estado"] = "ERROR";
            respuesta["mensaje"] = e.what();
            rep.send(zmq::buffer(respuesta.dump()), zmq::send_flags::none);
        }
    }
}

int main() {
    zmq::context_t context(1);

    // Socket SUB para escuchar la datos del Broker
    zmq::socket_t subscriber(context, ZMQ_SUB);
    subscriber.connect(SUB_BROKER);
    subscriber.set(zmq::sockopt::subscribe, "TOPIC_SENSOR");

    // Sockets PUSH para inyectar datos
    zmq::socket_t push_principal(context, ZMQ_PUSH);
    push_principal.connect(PUSH_BD_PRINCIPAL);

    zmq::socket_t push_replica(context, ZMQ_PUSH);
    push_replica.connect(PUSH_BD_REPLICA);

    zmq::socket_t push_semaforos(context, ZMQ_PUSH);
    push_semaforos.connect(PUSH_SEMAFOROS);

    // Diccionario en memoria para las lecturas de sensores dispersos
    std::map<std::string, DatosTrafico> datos_por_via;

    std::cout << "[PC2] Servicio de Analitica iniciado." << std::endl;
    std::cout << "[PC2] Recibiendo sensores desde " << SUB_BROKER << std::endl;
    std::cout << "[PC2] Enviando BD principal a " << PUSH_BD_PRINCIPAL << std::endl;
    std::cout << "[PC2] Enviando BD replica a " << PUSH_BD_REPLICA << std::endl;

    //hilo del operador para que trabaje sin bloquear la analítica en tiempo real
    std::thread hilo_operador(atender_operador);
    hilo_operador.detach();

    // Bucle principal de ingesta de datos
    while (true) {
        zmq::message_t update;
        if (!subscriber.recv(update, zmq::recv_flags::none)) {
            continue;
        }

        std::string msg = update.to_string();
        std::string prefijo = "TOPIC_SENSOR ";
        std::string json_str = msg.substr(prefijo.size());

        try {
            json data = json::parse(json_str);

            std::string tipo_sensor = data["tipo_sensor"];
            std::string interseccion = data["interseccion"];
            std::string frente = data["frente"];
            std::string llave = construir_llave(interseccion, frente);

            // Obtenemos la estructura de la vía correspondiente
            DatosTrafico& datos = datos_por_via[llave];

            // Rellenamos la estructura según el tipo de sensor que acaba de llegar
            if (tipo_sensor == "camara") {
                datos.Q = data["Q"];
                datos.tiene_camara = true;
                std::cout << "[ANALITICA] Camara " << interseccion << frente
                          << " Q=" << datos.Q << std::endl;
            } else if (tipo_sensor == "espira_inductiva") {
                datos.V = data["V"];
                datos.tiene_espira = true;
                std::cout << "[ANALITICA] Espira " << interseccion << frente
                          << " V=" << datos.V << std::endl;
            } else if (tipo_sensor == "gps") {
                datos.D = data["D"];
                datos.Vp = data["Vp"];
                datos.tiene_gps = true;
                std::cout << "[ANALITICA] GPS " << interseccion << frente
                          << " Vp=" << datos.Vp << " D=" << datos.D << std::endl;
            }

            // Guardamos la lectura individual para trazabilidad
            data["tipo_evento"] = "LECTURA_SENSOR";
            data["timestamp_analitica"] = obtener_timestamp();
            enviar_a_bases(push_principal, push_replica, data);

            // Si la informacion de la intersección está completa procesamos la lógica de control
            if (datos_completos(datos)) {
                json resultado = evaluar_reglas(interseccion, frente, datos);

                std::cout << "[ANALITICA] Resultado " << interseccion << frente
                          << " => " << resultado["estado"]
                          << " (Q=" << datos.Q
                          << ", V=" << datos.V
                          << ", Vp=" << datos.Vp
                          << ", D=" << datos.D << ")" << std::endl;

                // Guardamos y emitimos la orden al semáforo
                enviar_a_bases(push_principal, push_replica, resultado);
                enviar_a_semaforos(push_semaforos, resultado);
            }
        } catch (const std::exception& e) {
            std::cerr << "[ANALITICA] Error procesando evento JSON: " << e.what() << std::endl;
        }
    }

    return 0;
}