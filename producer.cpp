#include <iostream>
using namespace std;
#include <string>
#include <random>//3ashan el random prices
#include <thread>
#include <chrono>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <semaphore.h>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <csignal>
#include <cerrno>
#include <cctype>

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

struct alignas (Product) SharedBuffer
{
    int in;
    int out;
    int size;
    int processCount;
};

void logMessage(string name, string message)
{
    struct timespec currentTime;
    clock_gettime(CLOCK_REALTIME, &currentTime);

    tm* localTime = localtime(&currentTime.tv_sec);

    int milliseconds = currentTime.tv_nsec / 1000000;

    cerr << "["
         << put_time(localTime, "%m/%d/%Y %H:%M:%S")
         << "." << setfill('0') << setw(3) << milliseconds
         << "] " << name << ": " << message << endl;
}

int main(int argc, char* argv[])
{
if (argc != 6)
{
    cerr << "Invalid number of arguments" << endl;
    return 1;
}

string name = argv[1];
double mean = stod(argv[2]);
double stdDev = stod(argv[3]);//string to double
int sleeptime = stoi(argv[4]);
int buffersize = stoi(argv[5]);//string to integer

if (sleeptime < 0 || buffersize <= 0 || stdDev <= 0)
{
    cerr << "Invalid input values" << endl;
    return 1;
}

if (name.length() > 10)
{
    cerr << "Invalid commodity name" << endl;
    return 1;
}

for (int i = 0; i < name.length(); i++)
{
    name[i] = toupper((unsigned char)name[i]);
}

struct sigaction action;
action.sa_handler = handleSignal;
sigemptyset(&action.sa_mask);
action.sa_flags = 0;

sigaction(SIGINT, &action, nullptr);
sigaction(SIGTERM, &action, nullptr);

random_device rd;
mt19937 generator(rd());
normal_distribution<double> distribution(mean, stdDev);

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

while (running)
{
    double price = distribution(generator);

    logMessage(name, "generating a new value " + to_string(price));

    if (sem_wait(empty) == -1)
    {
        if (errno == EINTR && !running)
            break;

        cerr << "Failed to wait for empty" << endl;
        break;
    }

    if (!running)
    {
        sem_post(empty);
        break;
    }

    logMessage(name, "trying to get mutex on shared buffer");

    if (sem_wait(mutex) == -1)
    {
        sem_post(empty);

        if (errno == EINTR && !running)
            break;

        cerr << "Failed to get mutex" << endl;
        break;
    }

    logMessage(name, "placing " + to_string(price) + " on shared buffer");

    products[buffer->in].price = price;
    strcpy(products[buffer->in].name, name.c_str());

    buffer->in = (buffer->in + 1) % buffersize;

    sem_post(mutex);
    sem_post(full);

    logMessage(name, "sleeping for " + to_string(sleeptime) + " ms");

    this_thread::sleep_for(chrono::milliseconds(sleeptime));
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
