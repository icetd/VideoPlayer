#include "VideoThread.h"

VideoThread::VideoThread()
{
	m_VideoCapture = std::make_unique<VideoCapture>();
}

VideoThread::~VideoThread()
{
	StopAndJoin();
}

void VideoThread::SetOnRenderDataCallback(RenderDataCallback callback)
{
	OnRenderDataCallback = std::move(callback);
}

void VideoThread::SetUrl(const std::string &url)
{
	std::lock_guard<std::mutex> lock(m_urlMutex);
	if (m_Url == url)
		return;
	m_Url = url;
}

void VideoThread::SetStartStatus(bool is_start)
{
	const bool wasStarted = isStart.exchange(is_start);
	if (wasStarted && !is_start && m_VideoCapture)
		m_VideoCapture->RequestInterrupt();
}

void VideoThread::StopAndJoin()
{
	isStart.store(false);
	if (m_VideoCapture)
		m_VideoCapture->RequestInterrupt();
	MThread::stop();
}

void VideoThread::StartPlay()
{
	isStartCapture.store(false);
	isDecodeSucceed.store(false);

	std::string url;
	{
		std::lock_guard<std::mutex> lock(m_urlMutex);
		url = m_Url;
	}
	if (url.empty() || isStoped())
		return;

	m_VideoCapture->init();
	if (isStoped() || !isStart.load()) {
		m_VideoCapture->close();
		return;
	}

	m_VideoCapture->setReconnectParams(100, 2000);
	m_VideoCapture->setReconnect(true);

	if (!m_VideoCapture->open(url.c_str())) {
		m_VideoCapture->setReconnect(false);
		m_VideoCapture->close();
		m_Width.store(0);
		m_Height.store(0);
		return;
	}

	m_Width.store(m_VideoCapture->getWidth());
	m_Height.store(m_VideoCapture->getHeight());
	isStartCapture.store(true);
}

void VideoThread::StopPlay()
{
	isStartCapture.store(false);
	isDecodeSucceed.store(false);
	if (m_VideoCapture) {
		m_VideoCapture->setReconnect(false);
		m_VideoCapture->close();
	}
	m_Width.store(0);
	m_Height.store(0);
}

void VideoThread::run()
{
	while (!this->isStoped()) {
		if (isStart.load() && !isStartCapture.load()) {
			StartPlay();
			if (!isStartCapture.load() && !isStoped() && isStart.load()) {
				for (int i = 0; i < 5 && !isStoped() && isStart.load() &&
							!isStartCapture.load(); ++i) {
					this->sleepMs(100);
				}
			}
		} else if (!isStart.load() && isStartCapture.load()) {
			StopPlay();
		}

		if (isStartCapture.load() && !isStoped() && isStart.load()) {
			VideoFrame frame;
			if (m_VideoCapture->decode(frame)) {
				isDecodeSucceed.store(true);
				if (!isStoped() && OnRenderDataCallback && !frame.data.empty())
					OnRenderDataCallback(std::move(frame));

				const std::string &inputType = m_VideoCapture->getInputType();
				const int fps = m_VideoCapture->getFps();
				if (inputType == "rtsp" || inputType == "rtmp" ||
					inputType == "http") {
					this->sleepMs(10);
				} else if (fps > 0) {
					const int sleepTime = 1000 / fps - 5;
					this->sleepMs(sleepTime > 0 ? sleepTime : 0);
				} else {
					this->sleepMs(10);
				}
			} else {
				isDecodeSucceed.store(false);
				if (!isStoped() && isStart.load()) {
					StopPlay();
					this->sleepMs(500);
				}
			}
		} else {
			this->sleepMs(50);
		}
	}

	if (isStartCapture.load())
		StopPlay();
}
