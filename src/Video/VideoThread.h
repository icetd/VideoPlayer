#ifndef VIDEO_THREAD_H
#define VIDEO_THREAD_H

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include "../Core/MThread.h"
#include "VideoCapture.h"

class VideoThread : public MThread
{
public:
	VideoThread();
	~VideoThread();

	using RenderDataCallback = std::function<void(VideoFrame&&)>;

	void SetOnRenderDataCallback(RenderDataCallback callback);
	void SetUrl(const std::string &url);
	void SetStartStatus(bool is_start);

	bool GetStartStatus() const { return isStart.load(); }
	bool GetCaptureStatus() const { return isStartCapture.load(); }
	bool GetDecodeStatus() const { return isDecodeSucceed.load(); }

	int GetWidth() const { return m_Width.load(); }
	int GetHeight() const { return m_Height.load(); }

	void StopAndJoin();

protected:
	virtual void run() override;

private:
	std::atomic<int> m_Width{0};
	std::atomic<int> m_Height{0};

	std::unique_ptr<VideoCapture> m_VideoCapture;

	std::atomic<bool> isStart{false};
	std::atomic<bool> isStartCapture{false};
	std::atomic<bool> isDecodeSucceed{false};

	std::mutex m_urlMutex;
	std::string m_Url;

	RenderDataCallback OnRenderDataCallback;
	void StartPlay();
	void StopPlay();
};

#endif
