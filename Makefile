all: producer consumer

producer: producer.cpp
	g++ producer.cpp -o producer -pthread -lrt

consumer: consumer.cpp
	g++ consumer.cpp -o consumer -pthread -lrt

clean:
	rm -f producer consumer
