#ifndef VIDEO_LAYER_H
#define VIDEO_LAYER_H

#include "../Core/Layer.h"
#include "../Video/VideoThread.h"
#include "../Graphics/Renderer/Texture.h"
#include "../Utils/INIReader.h"
#include "../Video/VideoPackage.h"
#include "LogLayer.h"
#include <mutex>

class VideoLayer : public Layer
{
protected:
	virtual void OnAttach() override;
	virtual void OnUpdate(float ts) override;
	virtual void OnDetach() override;
	virtual void OnUIRender() override;

private:

	void ShowVideoControl();
	void ShowVideo();
	void ShowVideoShow();

	std::unique_ptr<VideoThread> m_VideoThread;
	std::unique_ptr<Texture> m_Texture;
	std::string m_url;
	std::vector<VideoFrame> m_frameList;
	VideoFrame m_lastFrame;
	std::mutex mutex_data;
	void OnRenderData(VideoFrame&& frame);
	void OnRenderVideo();

    std::unique_ptr<VideoThread> m_VideoThreadShow;
	std::unique_ptr<Texture> m_TextureShow;
	std::vector<VideoFrame> m_frameListShow;
	std::mutex mutex_data_show;
	void OnRenderDataShow(VideoFrame&& frame);
	void OnRenderVideoShow();

    void saveFrameAsJPEG(const std::vector<uint8_t>& frameData, int width, int height, const std::string& filename);
    std::unique_ptr <VideoPackage> m_VideoPackage;
    bool isSave = false;

    std::mutex dataMutex;

    std::string cur_picture_path;
    bool isShowPicture = false;
    void ShowImagePopup(const char* popup_title, const std::string &path, bool* is_open);

    std::string cur_video_path;
    bool isShowVideo = false;
    void ShowVideoPopup(const char* popup_title, const std::string &path, bool* is_open);

	INIReader *m_config = nullptr;
    char url_str[128] = "";
};

#endif
