#include <zmq.hpp>
#include <iostream>
#include <thread>
#include <chrono>
#include <string>


const std::string IP_PC1 = "10.177.102.147";

// puente entre los sensores locales y la red externa
void ejecutar_proxy(zmq::context_t* context) {
    // escucha a los sensores locales 
    zmq::socket_t frontend(*context, ZMQ_XSUB);
    frontend.bind("tcp://127.0.0.1:5555");

    // expone los datos consolidados hacia analítica a través de la red
    zmq::socket_t backend(*context, ZMQ_XPUB);
    backend.bind("tcp://" + IP_PC1 + ":5556");

    std::cout << "[PC1 BROKER] Enrutando mensajes PUB/SUB..." << std::endl;
    
    zmq::proxy(frontend, backend);
}

int main(int argc, char* argv[]) {
    std::string modo = "base";

    // Leemosla terminal para decidir la arquitectura
    if (argc >= 2) {
        modo = argv[1];
    }

    bool usar_hilo = (modo == "hilo" || modo == "thread" || modo == "multihilo");

    
    // En modo multihilo, le damos a ZeroMQ 2 hilos internos para procesar paquetes de red más rápido sin saturarse.
    int io_threads = usar_hilo ? 2 : 1;
    zmq::context_t context(io_threads);

    std::cout << "[PC1] Broker ZMQ iniciado en IP " << IP_PC1 << std::endl;
    std::cout << "[PC1] Modo de ejecucion: " << (usar_hilo ? "hilo" : "base") << std::endl;
    std::cout << "[PC1] I/O threads ZeroMQ: " << io_threads << std::endl;

    //  se define si es Monohilo o Multihilo
    
    
    if (usar_hilo) {
        
        // -Si es multihilo delegamos la función pesada (ejecutar_proxy) a un hilo secundario

        std::thread hilo_broker(ejecutar_proxy, &context);

        // Como el proxy se fue a otro hilo, nuestro hilo principal main queda libre para imprimir health-check sin bloquearse
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(30));
            std::cout << "[PC1] Broker con hilo activo y proceso principal disponible." << std::endl;
        }

        hilo_broker.join();
        
    } else {
        
        // En modo monohilo se llama a la función proxy en el hilo principal
        ejecutar_proxy(&context);
        
    }

    return 0;
}