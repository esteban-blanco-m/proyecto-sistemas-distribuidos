# Proyecto Sistemas Distribuidos

**Gestión inteligente de tráfico urbano con ZeroMQ y MongoDB**

Sistema distribuido en C++ que simula sensores de tráfico (cámaras, espiras y GPS) en las intersecciones de una ciudad. Los eventos viajan entre tres computadores conectados por una red overlay (ZeroTier). Se analizan en tiempo real para controlar los semáforos y se guardan en MongoDB, con una réplica que mantiene el sistema funcionando si cae la base principal.

▶️ [Video del funcionamiento](https://youtu.be/QRMAai-IiB4)

## Arquitectura

```mermaid
flowchart LR
    subgraph PC1["PC1 · Generación"]
        S["pc1_sensores<br/>cámara · espira · GPS<br/>PUB"] -->|5555| B["pc1_broker<br/>XSUB / XPUB<br/>modo base o multihilo"]
    end
    subgraph PC2["PC2 · Procesamiento"]
        A["pc2_analitica<br/>SUB · PUSH · REP"]
        SEM["pc2_control_semaforos<br/>PULL"]
        R["pc2_db_replica<br/>PULL · MongoDB local"]
    end
    subgraph PC3["PC3 · Almacenamiento y control"]
        DB["pc3_db_mongo<br/>PULL · REP"] --> M[(MongoDB principal)]
        MON["pc3_monitoreo_consulta<br/>REQ · operador"]
    end
    B -->|5556| A
    A -->|5559| SEM
    A -->|5557| DB
    A -->|5558| R
    R -. "5562 · resincronización" .-> DB
    MON -->|"5560 · órdenes"| A
    MON -->|"5561 · consultas"| DB
```

| Componente | Patrón ZeroMQ | Función |
|------------|---------------|---------|
| `pc1_sensores.cpp` | PUB | Genera eventos de cámaras, espiras y GPS con frecuencia y número de vías configurables |
| `pc1_broker.cpp` | XSUB / XPUB | Centraliza la publicación; modo simple o multihilo |
| `pc2_analitica.cpp` | SUB · PUSH · REP | Detecta congestión, decide los cambios de semáforo y distribuye cada evento con un `id_evento` único |
| `pc2_control_semaforos.cpp` | PULL | Aplica los cambios de estado de los semáforos |
| `pc2_db_replica.cpp` | PULL · REQ | Guarda una copia local y la reenvía a PC3 cuando vuelve a estar disponible |
| `pc3_db_mongo.cpp` | PULL · REP | Persiste en MongoDB, descarta duplicados y atiende las consultas |
| `pc3_monitoreo_consulta.cpp` | REQ | Interfaz del operador para consultar el estado y enviar órdenes |

## Tolerancia a fallos

```mermaid
sequenceDiagram
    participant A as Analítica (PC2)
    participant R as Réplica (PC2)
    participant P as Base principal (PC3)
    A->>P: evento (id_evento)
    A->>R: evento (id_evento)
    Note over P: PC3 se desconecta
    A->>R: sigue guardando eventos
    Note over P: PC3 se recupera
    R->>P: reenvía los eventos pendientes
    P->>P: inserta solo los id_evento que no tenía
```

## Requisitos

- g++ con C++17
- libzmq (`libzmq3-dev`)
- [nlohmann/json](https://github.com/nlohmann/json)
- [mongo-cxx-driver](https://www.mongodb.com/docs/languages/cpp/cpp-driver/current/) (`mongocxx`, `bsoncxx`)
- iperf3 para las pruebas de red

## Compilación

```bash
# PC1
g++ -std=c++17 pc1_broker.cpp   -o pc1_broker   -lzmq -pthread
g++ -std=c++17 pc1_sensores.cpp -o pc1_sensores -lzmq -pthread

# PC2
g++ -std=c++17 pc2_analitica.cpp         -o pc2_analitica         -lzmq -pthread
g++ -std=c++17 pc2_control_semaforos.cpp -o pc2_control_semaforos -lzmq
g++ -std=c++17 pc2_db_replica.cpp        -o pc2_db_replica        -lzmq -pthread $(pkg-config --cflags --libs libmongocxx)

# PC3
g++ -std=c++17 pc3_db_mongo.cpp           -o pc3_db_mongo           -lzmq -pthread $(pkg-config --cflags --libs libmongocxx)
g++ -std=c++17 pc3_monitoreo_consulta.cpp -o pc3_monitoreo_consulta -lzmq
```

## Orden de ejecución

1. **PC3:** `./pc3_db_mongo`
2. **PC2:** `./pc2_db_replica`, `./pc2_control_semaforos`, `./pc2_analitica`
3. **PC1:** `./pc1_broker base` (o `./pc1_broker hilo`) y luego `./pc1_sensores 10 1` (frecuencia en segundos y número de vías)
4. **PC3:** `./pc3_monitoreo_consulta`

Las IP de cada nodo están en el código y corresponden a la red ZeroTier usada en las pruebas; cámbialas para tu red.

## Documentación

- [Informe de la entrega 2](docs/informe-entrega-2.pdf)
- [Pruebas de rendimiento](docs/pruebas-de-rendimiento.pdf)

La etiqueta `entrega-1` marca la primera versión (sensores, broker, analítica, réplica y base de datos).

---

Proyecto del curso de Introducción a Sistemas Distribuidos, Pontificia Universidad Javeriana.
**Integrantes:** Sophie Mejía · Esteban Blanco
