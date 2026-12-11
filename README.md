# Proyecto Sistemas Distribuidos

**Gestión de movilidad urbana con ZeroMQ y MongoDB**

Sistema distribuido en C++ que simula sensores de tráfico en intersecciones de una ciudad. Los eventos viajan entre tres computadores por medio de ZeroMQ, se analizan en tiempo real y se guardan en MongoDB, con una réplica local como respaldo.

## Arquitectura

```mermaid
flowchart LR
    subgraph PC1["PC1 · Captura"]
        S["pc1_sensores<br/>PUB"] -->|5555| B["pc1_broker<br/>XSUB / XPUB"]
    end
    subgraph PC2["PC2 · Procesamiento"]
        A["pc2_analitica<br/>SUB + PUSH"]
        R["pc2_replica<br/>PULL · respaldo"]
    end
    subgraph PC3["PC3 · Persistencia"]
        DB["pc3_db_mongo<br/>PULL"] --> M[(MongoDB)]
    end
    B -->|5556| A
    A -->|5557| DB
    A -->|5558| R
```

| Componente | Patrón ZeroMQ | Función |
|------------|---------------|---------|
| `pc1_sensores.cpp` | PUB | Genera lecturas de sensores (`sensor_id`, `tipo_sensor`, `interseccion`, `velocidad_promedio`) |
| `pc1_broker.cpp` | XSUB / XPUB | Reenvía los eventos de los sensores hacia los suscriptores |
| `pc2_analitica.cpp` | SUB + PUSH | Analiza el tráfico y envía los resultados a la base de datos y a la réplica |
| `pc2_replica.cpp` | PULL | Guarda una copia local por si falla la persistencia |
| `pc3_db_mongo.cpp` | PULL | Inserta los eventos en MongoDB |

## Requisitos

- C++17
- [cppzmq](https://github.com/zeromq/cppzmq) / libzmq
- [mongo-cxx-driver](https://www.mongodb.com/docs/languages/cpp/cpp-driver/current/)
- [nlohmann/json](https://github.com/nlohmann/json)

## Compilación y ejecución

```bash
g++ -std=c++17 pc1_broker.cpp   -o broker   -lzmq
g++ -std=c++17 pc1_sensores.cpp -o sensores -lzmq
g++ -std=c++17 pc2_analitica.cpp -o analitica -lzmq
g++ -std=c++17 pc2_replica.cpp  -o replica  -lzmq
g++ -std=c++17 pc3_db_mongo.cpp -o db_mongo -lzmq $(pkg-config --cflags --libs libmongocxx)
```

Orden de arranque: `db_mongo` y `replica`, luego `broker`, `analitica` y por último `sensores`.

Las direcciones IP (`10.147.20.x`) corresponden a la red privada usada entre los tres equipos; cámbialas en el código para tu red.

---

Proyecto del curso de Sistemas Distribuidos, Pontificia Universidad Javeriana.
