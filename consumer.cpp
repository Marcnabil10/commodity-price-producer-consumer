#include <iostream>
#include <string>
#include <iomanip>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <semaphore.h>
#include <csignal>
#include <cerrno>

using namespace std;

volatile sig_atomic_t running = 1;

void handleSignal(int)
{
    running = 0;
}

struct Product
{
    char name[11];
    double price;
};

struct alignas(Product) SharedBuffer
{
    int in;
    int out;
    int size;
    int processCount;
};

int main(int argc, char* argv[])
{
    if (argc != 2)
    {
        cerr << "Invalid number of arguments" << endl;
        return 1;
    }

    int buffersize = stoi(argv[1]);

    if (buffersize <= 0)
    {
        cerr << "Invalid buffer size" << endl;
        return 1;
    }

    struct sigaction action;
    action.sa_handler = handleSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;

    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);

    size_t totalSize = sizeof(SharedBuffer) + sizeof(Product) * buffersize;

    sem_t* setup = sem_open("/market_setup", O_CREAT, 0666, 1);

    if (setup == SEM_FAILED)
    {
        cerr << "Failed to open setup semaphore" << endl;
        return 1;
    }

    if (sem_wait(setup) == -1)
    {
        cerr << "Failed to wait for setup semaphore" << endl;
        sem_close(setup);
        return 1;
    }

    bool firstProcess = false;

    int memoryID = shm_open("/market_buffer",
                            O_CREAT | O_EXCL | O_RDWR, 0666);

    if (memoryID != -1)
    {
        firstProcess = true;
    }
    else if (errno == EEXIST)
    {
        memoryID = shm_open("/market_buffer", O_RDWR, 0666);
    }

    if (memoryID == -1)
    {
        cerr << "Failed to open shared memory" << endl;
        sem_post(setup);
        sem_close(setup);
        return 1;
    }

    if (firstProcess)
    {
        if (ftruncate(memoryID, totalSize) == -1)
        {
            cerr << "Failed to set memory size" << endl;
            close(memoryID);
            shm_unlink("/market_buffer");
            sem_post(setup);
            sem_close(setup);
            return 1;
        }
    }

    void* memory = mmap(nullptr, totalSize, PROT_READ | PROT_WRITE,
                        MAP_SHARED, memoryID, 0);

    close(memoryID);

    if (memory == MAP_FAILED)
    {
        cerr << "Failed to map shared memory" << endl;

        if (firstProcess)
            shm_unlink("/market_buffer");

        sem_post(setup);
        sem_close(setup);
        return 1;
    }

    SharedBuffer* buffer = (SharedBuffer*)memory;
    Product* products = (Product*)(buffer + 1);

    if (firstProcess)
    {
        buffer->in = 0;
        buffer->out = 0;
        buffer->size = buffersize;
        buffer->processCount = 0;
    }

    if (buffer->size != buffersize)
    {
        cerr << "Buffer size mismatch" << endl;
        munmap(memory, totalSize);
        sem_post(setup);
        sem_close(setup);
        return 1;
    }

    sem_t* mutex;
    sem_t* empty;
    sem_t* full;

    if (firstProcess)
    {
        sem_unlink("/market_mutex");
        sem_unlink("/market_empty");
        sem_unlink("/market_full");

        mutex = sem_open("/market_mutex", O_CREAT, 0666, 1);
        empty = sem_open("/market_empty", O_CREAT, 0666, buffersize);
        full = sem_open("/market_full", O_CREAT, 0666, 0);
    }
    else
    {
        mutex = sem_open("/market_mutex", 0);
        empty = sem_open("/market_empty", 0);
        full = sem_open("/market_full", 0);
    }

    if (mutex == SEM_FAILED || empty == SEM_FAILED || full == SEM_FAILED)
    {
        cerr << "Failed to open semaphores" << endl;

        if (mutex != SEM_FAILED)
            sem_close(mutex);

        if (empty != SEM_FAILED)
            sem_close(empty);

        if (full != SEM_FAILED)
            sem_close(full);

        if (firstProcess)
        {
            sem_unlink("/market_mutex");
            sem_unlink("/market_empty");
            sem_unlink("/market_full");
            shm_unlink("/market_buffer");
        }

        munmap(memory, totalSize);
        sem_post(setup);
        sem_close(setup);
        return 1;
    }

    buffer->processCount++;

    sem_post(setup);

    string names[11] = {"ALUMINIUM", "COPPER", "COTTON", "CRUDEOIL",
                        "GOLD", "LEAD", "MENTHAOIL", "NATURALGAS",
                        "NICKEL", "SILVER", "ZINC"};

    double history[11][5] = {};
    int count[11] = {};
    double currentPrice[11] = {};
    double avgPrice[11] = {};

    string priceArrow[11], avgArrow[11];

    for (int i = 0; i < 11; i++)
    {
        priceArrow[i] = " ";
        avgArrow[i] = " ";
    }

    while (running)
    {
        cout << "\033[1;1H\033[2J";
        cout << fixed << setprecision(2);

        cout << "+--------------+-----------+-----------+\n";

        cout << "| " << left << setw(12) << "Commodity"
             << " | " << right << setw(7) << "Price"
             << "   | " << setw(7) << "AvgPrice" << "   |\n";

        cout << "+--------------+-----------+-----------+\n";

        for (int i = 0; i < 11; i++)
        {
            cout << "| " << left << setw(12) << names[i]
                 << " | " << right << setw(7) << currentPrice[i]
                 << " " << priceArrow[i]
                 << " | " << setw(7) << avgPrice[i]
                 << " " << avgArrow[i] << " |\n";
        }

        cout << "+--------------+-----------+-----------+\n" << flush;

        if (sem_wait(full) == -1)
        {
            if (errno == EINTR && !running)
                break;

            cerr << "Failed to wait for product" << endl;
            break;
        }

        if (!running)
        {
            sem_post(full);
            break;
        }

        if (sem_wait(mutex) == -1)
        {
            sem_post(full);

            if (errno == EINTR && !running)
                break;

            cerr << "Failed to lock buffer" << endl;
            break;
        }

        Product product = products[buffer->out];

        buffer->out = (buffer->out + 1) % buffersize;

        sem_post(mutex);
        sem_post(empty);

        for (int i = 0; i < 11; i++)
        {
            if (names[i] == product.name)
            {
                double oldPrice = currentPrice[i];
                double oldAvg = avgPrice[i];

                bool hasPrevious = (count[i] > 0);

                for (int j = 4; j > 0; j--)
                    history[i][j] = history[i][j - 1];

                history[i][0] = product.price;

                if (count[i] < 5)
                    count[i]++;

                currentPrice[i] = product.price;

                double sum = 0;

                for (int j = 0; j < count[i]; j++)
                    sum += history[i][j];

                avgPrice[i] = sum / count[i];

                priceArrow[i] = " ";
                avgArrow[i] = " ";

                if (hasPrevious)
                {
                    if (currentPrice[i] > oldPrice)
                        priceArrow[i] = "↑";
                    else if (currentPrice[i] < oldPrice)
                        priceArrow[i] = "↓";

                    if (avgPrice[i] > oldAvg)
                        avgArrow[i] = "↑";
                    else if (avgPrice[i] < oldAvg)
                        avgArrow[i] = "↓";
                }

                break;
            }
        }
    }

    int result;

    do
    {
        result = sem_wait(setup);
    }
    while (result == -1 && errno == EINTR);

    if (result == 0)
    {
        if (buffer->processCount > 0)
            buffer->processCount--;

        if (buffer->processCount == 0)
        {
            sem_unlink("/market_mutex");
            sem_unlink("/market_empty");
            sem_unlink("/market_full");
            shm_unlink("/market_buffer");
        }

        sem_post(setup);
    }

    sem_close(mutex);
    sem_close(empty);
    sem_close(full);
    sem_close(setup);

    munmap(memory, totalSize);

    return 0;
}
