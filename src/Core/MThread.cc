#include "MThread.h"
#include "log.h"


MThread::MThread() {}

MThread::~MThread() 
{
	this->stop();
}

void MThread::start()
{
	if (this->th.joinable()) {
		return;
	}
	this->stopState = false;
	this->th = std::thread(&MThread::run, this);
}

void MThread::stop()
{
	this->stopState = true;
	if (this->th.joinable() && this->th.get_id() != std::this_thread::get_id()) {
		this->th.join();
	}
}

void MThread::join()
{
	if (this->th.joinable()) {
		this->th.join();
	}
}

void MThread::detach()
{
	this->th.detach();
}

void MThread::sleep(int sec)
{
	std::this_thread::sleep_for(std::chrono::seconds(sec));
}

void MThread::sleepMs(int msec)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(msec));
}

std::thread::id MThread::getId()
{
	return this->th.get_id();
}

bool MThread::isStoped()
{
	return this->stopState;
}
