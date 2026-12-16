# Commodity Price Producer–Consumer

An Operating Systems lab in C++ that simulates commodity price updates using a bounded circular buffer in POSIX shared memory. Named semaphores coordinate producers and the consumer.

- `producer.cpp` generates prices for a commodity at a configurable interval.
- `consumer.cpp` displays the latest price and a moving average of up to five samples for each commodity.

## Build and run

Build on Linux with `g++` and `make`:

```bash
make
```

In one terminal, start the consumer with a buffer capacity of eight items:

```bash
./consumer 8
```

In a second terminal, start a producer:

```bash
./producer GOLD 1800 5 500 8
```

The producer arguments are the commodity, mean price, standard deviation, delay in milliseconds, and buffer capacity. Use the same buffer capacity for all processes. Start additional producers in separate terminals and press `Ctrl+C` in each terminal to stop the simulation.
