#include <iostream>
#include <string>
#include <thread>
#include <zmq.hpp>
#include <nlohmann/json.hpp>
#include <bsoncxx/json.hpp>
#include <mongocxx/client.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/uri.hpp>
#include <mongocxx/options/find.hpp>

using json = nlohmann::json;


const std::string IP_PC3 = "10.177.102.11";

//queries para MongoDB basado en lo que pide el operador
std::string filtro_para_consulta(const json& solicitud) {
    std::string tipo = solicitud.value("tipo", "ULTIMOS");

    if (tipo == "INTERSECCION") {
        std::string interseccion = solicitud.value("interseccion", "INT_A1");
        return "{\"interseccion\":\"" + interseccion + "\"}";
    }

    if (tipo == "CONGESTIONES") {
        return "{\"estado\":\"CONGESTION\"}";
    }

    if (tipo == "PRIORIZACIONES") {
        return "{\"tipo_evento\":\"PRIORIZACION\"}";
    }

    // operadores $gte, mayor o igual y $lte, menor o igual para acotar ventanas de tiempo
    if (tipo == "RANGO" || tipo == "CONTAR_RANGO") {
        std::string desde = solicitud.value("desde", "2026-01-01T00:00:00");
        std::string hasta = solicitud.value("hasta", "2026-12-31T23:59:59");
        return "{\"timestamp\":{\"$gte\":\"" + desde + "\",\"$lte\":\"" + hasta + "\"}}";
    }

    // Retorna un JSON vacío, trae todo por defecto
    return "{}";
}

// Separa el tráfico en tiempo real del tráfico de recuperación
json guardar_documento(mongocxx::collection& collection, const std::string& json_str, const std::string& fuente) {
    json respuesta;
    try {
        json data = json::parse(json_str);
        
        // Extraemos el ID que nos mandó Analítica
        std::string id_evento = data.value("id_evento", "");

        auto bson_doc = bsoncxx::from_json(json_str);
        
        if (fuente == "REPLICA_PC2") {
            // Como son datos históricos, hacemos un find_onepara no meter algo que ya estaba
            std::string filtro_texto = "{\"id_evento\":\"" + id_evento + "\"}";
            auto filtro = bsoncxx::from_json(filtro_texto);
            if (collection.find_one(filtro.view())) {
                respuesta["estado"] = "DUPLICADO";
                return respuesta;
            }
            collection.insert_one(bson_doc.view());
        } else {
            
            // Sin validaciones extra
            collection.insert_one(bson_doc.view());
        }

        respuesta["estado"] = "OK. Registro guardado en BD principal";
    } catch (const std::exception& e) {
        respuesta["estado"] = "ERROR";
        respuesta["mensaje"] = e.what();
    }
    return respuesta;
}

// Hilo principal de PULL desde Analítica
void recibir_registros() {
    mongocxx::client conn{mongocxx::uri{"mongodb://localhost:27017"}};
    auto collection = conn["trafico_urbano"]["eventos"];

    zmq::context_t context(1);
    zmq::socket_t puller(context, ZMQ_PULL);
    puller.bind("tcp://" + IP_PC3 + ":5557");

    std::cout << "[PC3 BD] MongoDB principal escuchando en tcp://" << IP_PC3 << ":5557" << std::endl;

    while (true) {
        zmq::message_t message;

        if (!puller.recv(message, zmq::recv_flags::none)) {
            std::cerr << "[PC3 BD] Error al recibir mensaje." << std::endl;
            continue;
        }

        // Le pasamos el tag "ANALITICA" para la funcion de guardado
        json respuesta = guardar_documento(collection, message.to_string(), "ANALITICA");
        std::cout << "[PC3 BD] " << respuesta.value("estado", "SIN_ESTADO")
                  << " - " << respuesta.value("mensaje", "") << std::endl;
    }
}

// Hilo 2 para responderle al PC2 cuando este intenta enviar su réplica
void atender_sincronizacion_replica() {
    mongocxx::client conn{mongocxx::uri{"mongodb://localhost:27017"}};
    auto collection = conn["trafico_urbano"]["eventos"];

    zmq::context_t context(1);
    zmq::socket_t responder(context, ZMQ_REP);
    responder.bind("tcp://" + IP_PC3 + ":5562");

    std::cout << "[PC3 SYNC] Esperando resincronizacion desde replica en tcp://"
              << IP_PC3 << ":5562" << std::endl;

    while (true) {
        zmq::message_t message;
        if (!responder.recv(message, zmq::recv_flags::none)) {
            continue;
        }

        // Le pasamos el tag "REPLICA_PC2" para la validación de duplicados
        json respuesta = guardar_documento(collection, message.to_string(), "REPLICA_PC2");
        responder.send(zmq::buffer(respuesta.dump()), zmq::send_flags::none);
    }
}

// Hilo 3 que manda datos al menú del operador
void atender_consultas() {
    mongocxx::client conn{mongocxx::uri{"mongodb://localhost:27017"}};
    auto collection = conn["trafico_urbano"]["eventos"];

    zmq::context_t context(1);
    zmq::socket_t responder(context, ZMQ_REP);

    responder.bind("tcp://127.0.0.1:5561");

    std::cout << "[PC3 CONSULTAS] Servicio de consultas escuchando en 127.0.0.1:5561" << std::endl;

    while (true) {
        zmq::message_t solicitud_msg;

        if (!responder.recv(solicitud_msg, zmq::recv_flags::none)) {
            continue;
        }

        try {
            json solicitud = json::parse(solicitud_msg.to_string());
            int limite = solicitud.value("limite", 10);
            
            // Bandera para la Opción 8, si es true, no empaquetamos
            bool solo_contar = solicitud.value("solo_contar", false);

            std::string filtro_texto = filtro_para_consulta(solicitud);
            auto filtro = bsoncxx::from_json(filtro_texto);

            mongocxx::options::find opciones;
            
            // Ordenamos por _id descendente para traer siempre lo más reciente primero
            auto orden = bsoncxx::from_json("{\"_id\": -1}");
            opciones.sort(orden.view());

            if (!solo_contar) {
                opciones.limit(limite);
            }

            auto cursor = collection.find(filtro.view(), opciones);

            json respuesta;
            respuesta["estado"] = "OK";
            respuesta["filtro"] = filtro_texto;
            respuesta["resultados"] = json::array();

            int contador = 0;
            for (auto&& doc : cursor) {
                // Si la bandera está activa, no serializamos, envia el BSON entero
                if (!solo_contar) {
                    respuesta["resultados"].push_back(bsoncxx::to_json(doc));
                }
                contador++;
            }

            // Devolvemos el conteo
            respuesta["cantidad"] = contador;
            if (solo_contar) {
                respuesta["mensaje"] = "Cantidad de registros encontrados en la ventana de tiempo";
            }
            responder.send(zmq::buffer(respuesta.dump()), zmq::send_flags::none);
        } catch (const std::exception& e) {
            json respuesta;
            respuesta["estado"] = "ERROR";
            respuesta["mensaje"] = e.what();
            responder.send(zmq::buffer(respuesta.dump()), zmq::send_flags::none);
        }
    }
}

int main() {
    mongocxx::instance inst{};

    std::cout << "[PC3] Base de Datos Principal MongoDB iniciada." << std::endl;

    // Lanzamos los 3 procesos en paralelo
    std::thread hilo_registros(recibir_registros);
    std::thread hilo_consultas(atender_consultas);
    std::thread hilo_sync(atender_sincronizacion_replica);

    // Mantenemos el programa principal en ejecución
    hilo_registros.join();
    hilo_consultas.join();
    hilo_sync.join();

    return 0;
}