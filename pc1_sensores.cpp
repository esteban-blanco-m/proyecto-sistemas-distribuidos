#include <zmq.hpp>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
#include <cstdlib>
#include <ctime>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <nlohmann/json.hpp>
#include <atomic>

//contadorpara garantizar que si dos hilos disparan datos en el mismo milisegundo, sus IDs sigan siendo únicos.
std::atomic<uint64_t> contador_global{0};

// Generador de IDs únicos
std::string generar_id_evento(const std::string& sensor_id) {
    auto ahora = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        ahora.time_since_epoch()).count();
    uint64_t seq = contador_global.fetch_add(1);
    return sensor_id + "-" + std::to_string(ms) + "-" + std::to_string(seq % 100000);
}

using json = nlohmann::json;

/*
    PC1 - SENSORES SIMULADOS

    Cada via activa tiene tres sensores simulados:
        1. Camara: longitud de cola Q.
        2. Espira inductiva: conteo vehicular V.
        3. GPS: densidad D y velocidad promedio Vp.

    Para las pruebas de rendimiento se puede controlar por consola:
        ./pc1_sensores <frecuencia_segundos> <vias_activas> <filas> <columnas>

  
    Si no se pasan argumentos, se mantiene una simulacion de la ciudad 6x9.
*/

const int N_CALLES_DEFECTO = 6;
const int M_CARRERAS_DEFECTO = 9;
const int FRECUENCIA_DEFECTO = 10;

// Los sensores se conectan al Broker 
const std::string BROKER_LOCAL = "tcp://127.0.0.1:5555";

//garantizar que en la sustentación siempre haya una vía congestionada
const bool FORZAR_CONGESTION_INT_A1 = true;

struct ViaSimulada {
    std::string interseccion;
    std::string frente;
};

// Crea la marca de tiempo
std::string obtener_timestamp() {
    auto ahora = std::chrono::system_clock::now();
    std::time_t tiempo = std::chrono::system_clock::to_time_t(ahora);
    std::tm tm_local = *std::localtime(&tiempo);

    std::ostringstream oss;
    oss << std::put_time(&tm_local, "%Y-%m-%dT%H:%M:%S");
    return oss.str();
}

// Envía el mensaje a ZeroMQ agregándole el prefijo del Topic para que el Broker sepa enrutarlo
void publicar_evento(zmq::socket_t& publisher, const json& evento) {
    std::string mensaje = "TOPIC_SENSOR " + evento.dump();
    publisher.send(zmq::buffer(mensaje), zmq::send_flags::none);
}

// Genera la ciudad multiplicada por sus 2 frentes
std::vector<ViaSimulada> construir_vias(int n_calles, int m_carreras, int cantidad_vias) {
    std::vector<ViaSimulada> vias;
    std::string frentes[] = {"_CALLE", "_CARRERA"};

    for (int i = 0; i < n_calles; i++) {
        char fila = 'A' + i; // Convierte 0 en 'A', 1 en 'B' etc
        for (int col = 1; col <= m_carreras; col++) {
            std::string inter = "INT_" + std::string(1, fila) + std::to_string(col);
            for (const std::string& frente : frentes) {
                vias.push_back({inter, frente});
                // Cortamos si ya alcanzamos el límite de carga que pedimos por consola
                if ((int)vias.size() >= cantidad_vias) {
                    return vias;
                }
            }
        }
    }

    return vias;
}

// Hilo de ejecución individual, cada vía vive en su propio hilo para simular asincronía real.
void simular_via(const ViaSimulada via, zmq::context_t* context, int frecuencia_segundos) {
    zmq::socket_t publisher(*context, ZMQ_PUB);
    publisher.connect(BROKER_LOCAL);

    while (true) {
        int Q;  // Cola vehicular
        int Vp; // Velocidad promedio
        int D;  // Densidad
        int V;  // Conteo de vehículos

        // Forzamos números críticos en A1_CALLE
        if (FORZAR_CONGESTION_INT_A1 && via.interseccion == "INT_A1" && via.frente == "_CALLE") {
            Q = rand() % 16 + 15;   // 15 a 30 vehiculos en cola (ALTO).
            Vp = rand() % 11;       // 0 a 10 km/h (MUY LENTO).
            D = rand() % 21 + 40;   // 40 a 60 veh/km (MUY DENSO).
            V = rand() % 15 + 18;   // 18 a 32 vehiculos contados.
        } else {
            // Tráfico fluido y normal para el resto de la ciudad
            Q = rand() % 5;         // 0 a 4 vehiculos en cola.
            Vp = rand() % 26 + 35;  // 35 a 60 km/h.
            D = rand() % 20;        // 0 a 19 veh/km.
            V = rand() % 8 + 1;     // 1 a 8 vehiculos contados.
        }

        std::string timestamp = obtener_timestamp();

        // Construimos y disparamos cámara
        json evento_camara;
        evento_camara["sensor_id"] = "CAM-" + via.interseccion + via.frente;
        evento_camara["tipo_sensor"] = "camara";
        evento_camara["interseccion"] = via.interseccion;
        evento_camara["frente"] = via.frente;
        evento_camara["Q"] = Q;
        evento_camara["volumen"] = Q;
        evento_camara["timestamp"] = timestamp;
        evento_camara["id_evento"] = generar_id_evento("CAM-" + via.interseccion + via.frente);
        publicar_evento(publisher, evento_camara);


        // Construimos y disparamos el espira
        json evento_espira;
        evento_espira["sensor_id"] = "ESP-" + via.interseccion + via.frente;
        evento_espira["tipo_sensor"] = "espira_inductiva";
        evento_espira["interseccion"] = via.interseccion;
        evento_espira["frente"] = via.frente;
        evento_espira["V"] = V;
        evento_espira["vehiculos_contados"] = V;
        evento_espira["intervalo_segundos"] = frecuencia_segundos;
        evento_espira["timestamp"] = timestamp;
        evento_espira["id_evento"] = generar_id_evento("ESP-" + via.interseccion + via.frente);
        publicar_evento(publisher, evento_espira);


        // Construimos y disparamos GPS
        json evento_gps;
        evento_gps["sensor_id"] = "GPS-" + via.interseccion + via.frente;
        evento_gps["tipo_sensor"] = "gps";
        evento_gps["interseccion"] = via.interseccion;
        evento_gps["frente"] = via.frente;
        evento_gps["D"] = D;
        evento_gps["Vp"] = Vp;
        evento_gps["velocidad_promedio"] = Vp;
        evento_gps["nivel_congestion"] = (Vp <= 10 || D >= 40) ? "ALTA" : "NORMAL";
        evento_gps["timestamp"] = timestamp;
        evento_gps["id_evento"] = generar_id_evento("GPS-" + via.interseccion + via.frente);
        publicar_evento(publisher, evento_gps);
        
        std::cout << "[PC1 SENSORES] Eventos enviados para "
                  << via.interseccion << via.frente
                  << " cada " << frecuencia_segundos << " segundos." << std::endl;

        // El hilo se duerme hasta su próximo ciclo de envío 
        std::this_thread::sleep_for(std::chrono::seconds(frecuencia_segundos));
    }
}

int main(int argc, char* argv[]) {

    srand(time(NULL));

    int frecuencia_segundos = FRECUENCIA_DEFECTO;
    int n_calles = N_CALLES_DEFECTO;
    int m_carreras = M_CARRERAS_DEFECTO;
    int vias_activas = N_CALLES_DEFECTO * M_CARRERAS_DEFECTO * 2;

    // Lectura dinámica de parámetros por consola 
    if (argc >= 2) {
        frecuencia_segundos = std::max(1, std::atoi(argv[1]));
    }
    if (argc >= 3) {
        vias_activas = std::max(1, std::atoi(argv[2]));
    }
    if (argc >= 4) {
        n_calles = std::max(1, std::atoi(argv[3]));
    }
    if (argc >= 5) {
        m_carreras = std::max(1, std::atoi(argv[4]));
    }

    
    int max_vias = n_calles * m_carreras * 2;
    vias_activas = std::min(vias_activas, max_vias);

    zmq::context_t context(1);
    std::vector<std::thread> hilos_sensores;
    std::vector<ViaSimulada> vias = construir_vias(n_calles, m_carreras, vias_activas);

    std::cout << "[PC1] Ciudad " << n_calles << "x" << m_carreras << "." << std::endl;
    std::cout << "[PC1] Vias activas: " << vias_activas << std::endl;
    std::cout << "[PC1] Cada via activa genera 3 sensores: camara, espira y GPS." << std::endl;
    std::cout << "[PC1] Frecuencia de datos: " << frecuencia_segundos << " segundos." << std::endl;
    std::cout << "[PC1] Publicando hacia broker local en " << BROKER_LOCAL << std::endl;

    if (FORZAR_CONGESTION_INT_A1) {
        std::cout << "[PC1] Prueba activa: congestion automatica en INT_A1_CALLE." << std::endl;
    }

    // Levantamos todos los simuladores. 
    // Si vias_activas es n, se levantan n hilos publicando a la vez.
    for (const ViaSimulada& via : vias) {
        hilos_sensores.push_back(std::thread(simular_via, via, &context, frecuencia_segundos));
    }

    // Evitamos que el proceso main muera esperando la ejecución infinita de los hilos
    for (auto& t : hilos_sensores) {
        t.join();
    }

    return 0;
}