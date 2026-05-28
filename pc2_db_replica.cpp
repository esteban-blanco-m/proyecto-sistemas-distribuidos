#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <zmq.hpp>
#include <nlohmann/json.hpp>
#include <bsoncxx/json.hpp>
#include <mongocxx/client.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/uri.hpp>

using json = nlohmann::json;

// Definimos la IP y endpoint del PC3 para la resincronización de la base de datos
const std::string IP_PC3 = "10.177.102.11";
const std::string ENDPOINT_SYNC_PC3 = "tcp://" + IP_PC3 + ":5562";


const std::string COLOR_RESET = "\033[0m";
const std::string COLOR_VERDE_NEGRITA = "\033[1;32m";
const std::string COLOR_AMARILLO_NEGRITA = "\033[1;33m";
const std::string COLOR_CYAN = "\033[0;36m";

// Este hilo se encarga exclusivamente de recibir los datos que llegan desde Analítica en tiempo real
void recibir_registros_replica() {
    // Nos conectamos a la base de datos local de PC2 (la réplica de respaldo)
    mongocxx::client conn{mongocxx::uri{"mongodb://localhost:27017"}};
    auto collection = conn["trafico_urbano"]["eventos_replica"];

    // Usamos un socket PULL para recibir los mensajes que Analítica nos envía con 
    zmq::context_t context(1);
    zmq::socket_t puller(context, ZMQ_PULL);

    // Escuchamos por el puerto 5558
    puller.bind("tcp://0.0.0.0:5558");

    std::cout << "[PC2 REPLICA] Base de Datos Replica iniciada en puerto 5558." << std::endl;


    while (true) {
        zmq::message_t message;

        // Recibimos el mensaje y si falla, avisamos pero no detenemos el hilo
        if (!puller.recv(message, zmq::recv_flags::none)) {
            std::cerr << "[PC2 REPLICA] Error al recibir mensaje." << std::endl;
            continue;
        }

        std::string json_str = message.to_string();

        // Parseamos el JSON a BSON y guardamos directamente
       
        auto bson_doc = bsoncxx::from_json(json_str);
        collection.insert_one(bson_doc.view());
        std::cout << COLOR_CYAN << "[PC2 REPLICA] Registro guardado en BD local." << COLOR_RESET << std::endl;
    }
}

// hilo en segundo para actualizar PC3
void sincronizar_con_pc3() {
    mongocxx::client conn{mongocxx::uri{"mongodb://localhost:27017"}};
    auto collection = conn["trafico_urbano"]["eventos_replica"];
    
    // Filtro vacío porque queremos consultar todos los registros historicos que tengamos
    auto filtro_todo = bsoncxx::from_json("{}");

    while (true) {
        // Dormimos el hilo 15 segundos entre ciclos 
        std::this_thread::sleep_for(std::chrono::seconds(15));

        try {
            // Preparamos un socket REQ para pedirle a PC3 que guarde los datos perdidos
            zmq::context_t context(1);
            zmq::socket_t req(context, ZMQ_REQ);
            
            // Configuramos timeouts cortos para evitar bloqueos si PC3 se cayó
            req.set(zmq::sockopt::rcvtimeo, 1000);
            req.set(zmq::sockopt::sndtimeo, 1000);
            req.set(zmq::sockopt::linger, 0);
            req.connect(ENDPOINT_SYNC_PC3);

            int enviados = 0;
            int confirmados = 0;

            // Extraemos todo lo que hay en la colección local
            auto cursor = collection.find(filtro_todo.view());
            for (auto&& doc : cursor) {
                std::string texto = bsoncxx::to_json(doc);
                enviados++;

                // Intentamos enviar a PC3
                auto enviado = req.send(zmq::buffer(texto), zmq::send_flags::none);
                if (!enviado) {
                    std::cout << COLOR_AMARILLO_NEGRITA << "[ALERTA] PC3 no disponible. Acumulando en replica local..." << COLOR_RESET << std::endl;
                    break; // Cortamos el ciclo si falla el envío
                }

                // Esperamos confirmación de guardado o duplicado de PC3
                zmq::message_t respuesta_msg;
                auto recibido = req.recv(respuesta_msg, zmq::recv_flags::none);
                if (!recibido) {
                    std::cout << COLOR_AMARILLO_NEGRITA << "[ALERTA] PC3 dejo de responder durante la sincronizacion." << COLOR_RESET << std::endl;
                    break; // Si PC3 no responde a tiempo cortamos y probamos en 15 seg
                }

                json respuesta = json::parse(respuesta_msg.to_string());
                std::string estado = respuesta.value("estado", "SIN_ESTADO");
                
                // Si guardo o si ya lo tenía es un éxito
                if (estado == "OK" || estado == "DUPLICADO") {
                    confirmados++;
                }
            }

            // Si logramos mover datos, imprimimos para saber que la conexion con pc3 se recuperó o está vigente
            if (enviados > 0 && confirmados > 0) {
                std::cout << "\n" << COLOR_VERDE_NEGRITA
                          << "====================================================================\n"
                          << "  [RECUPERACION EXITOSA] RESINCRONIZACION CON PC3 COMPLETADA \n"
                          << "    -> Registros confirmados en BD Principal: " << confirmados << " de " << enviados << "\n"
                          << "====================================================================\n"
                          << COLOR_RESET;
            }
        } catch (const std::exception& e) {
            std::cout << "[PC2 REPLICA] Sincronizacion pendiente. Detalle: " << e.what() << std::endl;
        }
    }
}

int main() {

    mongocxx::instance inst{};

    // Recivir de analitica y actualizar pc3 en hilos separados
    std::thread hilo_recepcion(recibir_registros_replica);
    std::thread hilo_sync(sincronizar_con_pc3);

    hilo_recepcion.join();
    hilo_sync.join();

    return 0;
}