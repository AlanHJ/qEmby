#ifndef CONFIG_KEYS_H
#define CONFIG_KEYS_H

#include <QString>

namespace ConfigKeys {



inline QString forServer(const QString& serverId, const char* baseKey) {
    return QStringLiteral("server/%1/%2").arg(serverId, baseKey);
}


inline QString forLibrary(const QString& serverId, const QString& libraryId, const char* baseKey) {
    return QStringLiteral("server/%1/library/%2/%3").arg(serverId, libraryId, baseKey);
}


inline QString forCategory(const QString& serverId, const QString& categoryId, const char* baseKey) {
    return QStringLiteral("server/%1/category/%2/%3").arg(serverId, categoryId, baseKey);
}


inline QString forServerMedia(const QString& serverId, const QString& mediaId, const char* baseKey) {
    return QStringLiteral("%1/%2/%3").arg(QString::fromLatin1(baseKey), serverId, mediaId);
}


inline QString forServerMediaSource(const QString& serverId, const QString& mediaId,
                                    const QString& sourceId, const char* baseKey) {
    return QStringLiteral("%1/%2/%3/%4")
        .arg(QString::fromLatin1(baseKey), serverId, mediaId, sourceId);
}



constexpr const char* Language = "general/language";
constexpr const char* RememberServer = "general/remember_server";
constexpr const char* LastSelectedServerId = "general/last_selected_server_id";
constexpr const char* CloseToTray = "general/close_to_tray";
constexpr const char* SingleApplication = "general/single_application";
constexpr const char* CheckForUpdates = "general/check_for_updates";
constexpr const char* IgnoredUpdateVersion = "general/ignored_update_version";
constexpr const char* LogEnable = "general/log_enable";
constexpr const char* ApiTimeout = "general/api_timeout";
constexpr const char* ImageCacheLimit = "general/image_cache_limit";




constexpr const char* ProxyMode             = "network/proxy_mode";
constexpr const char* ProxyType             = "network/proxy_type";
constexpr const char* ProxyHost             = "network/proxy_host";
constexpr const char* ProxyPort             = "network/proxy_port";
constexpr const char* ProxyUsername         = "network/proxy_username";
constexpr const char* ProxyPassword         = "network/proxy_password";
constexpr const char* ProxyBypassLocalhost  = "network/proxy_bypass_local";
constexpr const char* UserAgentEnabled      = "network/user_agent_enabled";
constexpr const char* UserAgentValue        = "network/user_agent_value";




constexpr const char* ThemeMode = "appearance/theme_mode";
constexpr const char* DefaultLibraryView = "appearance/default_library_view";
constexpr const char* FontSize = "appearance/font_size";
constexpr const char* SidebarPosition = "appearance/sidebar_position";
constexpr const char* SidebarPinned = "appearance/sidebar_pinned";
constexpr const char* SidebarCustomEnabled = "appearance/sidebar_custom_enabled";
constexpr const char* SidebarHideSearch = "appearance/sidebar_hide_search";
constexpr const char* SidebarHideHome = "appearance/sidebar_hide_home";
constexpr const char* SidebarHideFavorites = "appearance/sidebar_hide_favorites";
constexpr const char* StartupWindowState = "appearance/startup_window_state";

constexpr const char* HomeGeometry = "window/home_geometry";
constexpr const char* HomeMaximized = "window/home_maximized";
constexpr const char* HomeCustomWidth = "window/home_width";
constexpr const char* HomeCustomHeight = "window/home_height";
constexpr const char* HomeRememberPosition = "window/home_position";

constexpr const char* LegacyPlayerWindowMode = "window/player_mode";
constexpr const char* LegacyPlayerCustomWidth = "window/player_width";
constexpr const char* LegacyPlayerCustomHeight = "window/player_height";
constexpr const char* EmbeddedPlayerMode = "window/embedded_mode";
constexpr const char* EmbeddedPlayerScalePercent = "window/embedded_scale_percent";
constexpr const char* EmbeddedPlayerWidth = "window/embedded_width";
constexpr const char* EmbeddedPlayerHeight = "window/embedded_height";
constexpr const char* EmbeddedPlayerCustomAspect = "window/embedded_custom_aspect";
constexpr const char* IndependentPlayerMode = "window/independent_mode";
constexpr const char* IndependentPlayerScalePercent = "window/independent_scale_percent";
constexpr const char* IndependentPlayerWidth = "window/independent_width";
constexpr const char* IndependentPlayerHeight = "window/independent_height";
constexpr const char* IndependentPlayerCustomAspect = "window/independent_custom_aspect";
constexpr const char* EmbeddedPlayerGeometry = "window/embedded_geometry";
constexpr const char* PlayerGeometry = "window/player_geometry";
constexpr const char* PlayerRememberPosition = "window/player_position";
constexpr const char* PlayerKeepVideoAspectOnResize = "window/player_keep_video_aspect_on_resize";
constexpr const char* HomeFullscreen = "window/home_fullscreen";
constexpr const char* EmbeddedPlayerState = "window/embedded_state";
constexpr const char* EmbeddedPlayerFullscreenScale = "window/embedded_fullscreen_scale";
constexpr const char* EmbeddedPlayerResizeOnce = "window/embedded_resize_once";
constexpr const char* IndependentPlayerState = "window/independent_state";
constexpr const char* IndependentPlayerFullscreenScale = "window/independent_fullscreen_scale";
constexpr const char* IndependentPlayerResizeOnce = "window/independent_resize_once";
constexpr const char* UiAnimations = "appearance/ui_animations";
constexpr const char* SearchHistoryEnabled = "appearance/search_history_enabled";
constexpr const char* SearchAutocompleteEnabled = "appearance/search_autocomplete_enabled";
constexpr const char* ShowRecommended = "library/show_recommended";
constexpr const char* ShowMediaCarousel = "library/show_media_carousel";
constexpr const char* MediaCarouselCount = "library/media_carousel_count";
constexpr const char* MediaCarouselHeightPercent = "library/media_carousel_height_percent";
constexpr const char* ShowContinueWatching = "library/show_continue_watching";
constexpr const char* ShowLatestAdded = "library/show_latest_added";
constexpr const char* ShowCompletedWatching = "library/show_completed_watching";
constexpr const char* ContinueWatchingRequestLimit =
    "library/continue_watching_request_limit";
constexpr const char* LatestMediaRequestLimit =
    "library/latest_media_request_limit";
constexpr const char* RecommendedRequestLimit =
    "library/recommended_request_limit";
constexpr const char* CompletedWatchingRequestLimit =
    "library/completed_watching_request_limit";
constexpr const char* ShowMediaLibraries = "library/show_media_libraries";
constexpr const char* ShowEachLibrary = "library/show_each_library";
constexpr const char* ShowLiveTv = "library/show_live_tv";
constexpr const char* ShowMusic = "library/show_music";
constexpr const char* HomeSectionOrderVersion = "library/home_section_order_version";

constexpr const char* HiddenHomeLibraries = "library/hidden_home_libraries";
constexpr const char* ShowFavoriteFolders = "library/show_favorite_folders";
constexpr const char* CustomHomeSectionOrderEnabled =
    "library/custom_home_section_order_enabled";
constexpr const char* HomeSectionOrder = "library/home_section_order";
constexpr const char* ImageQuality = "library/image_quality";
constexpr const char* ShimmerAnimation = "library/shimmer_animation";
constexpr const char* AdaptiveImages = "library/adaptive_images";
constexpr const char* AutoArtworkLayout = "library/auto_artwork_layout";
  constexpr const char* ArtworkLayoutMode = "library/artwork_layout_mode";
constexpr const char* ScanLibraryArtwork = "library/scan_library_artwork";
constexpr const char* ScanLibraryArtworkEndpoint = "library/scan_library_artwork_endpoint";
constexpr const char* ShowMediaTooltips = "library/show_media_tooltips";
constexpr const char* ShowMediaPlaybackProgress = "library/show_media_playback_progress";
constexpr const char* ShowCoverRating = "library/show_cover_rating";


constexpr const char* LibrarySortIndex = "sort/index";
constexpr const char* LibrarySortDescending = "sort/descending";
constexpr const char* LibraryViewMode = "view/mode";
constexpr const char* LibraryTabIndex = "tab/index";


constexpr const char* CategoryViewMode = "view/mode";


constexpr const char* SearchSortIndex = "search/sort/index";
constexpr const char* SearchSortDescending = "search/sort/descending";




constexpr const char* DataCacheDuration = "cache/data_cache_duration";
constexpr const char* ImageCacheDuration = "cache/image_cache_duration";




constexpr const char* PlayerHwDec = "player/hw_decoding";
constexpr const char* PlayerHwDecEnabled = "player/hw_decoding_enabled";
constexpr const char* PlayerHwDecPriority = "player/hw_decoding_priority";
constexpr const char* PlayerGpuDevice = "player/gpu_device";
constexpr const char* PlayerVo = "player/video_output";
constexpr const char* PlayerRenderer = "player/renderer";
constexpr const char* PlayerVideoSync = "player/video_sync";
constexpr const char* PlayerDefaultScale = "player/default_scale";
constexpr const char* PlayerAudioLang = "player/audio_lang";
constexpr const char* PlayerSubLang = "player/sub_lang";
constexpr const char* PlayerHideSubtitles = "player/hide_subtitles";
constexpr const char* PlayerAiKeepSourceSubtitles = "ai/keep_source_subtitles";
constexpr const char* PlayerPreferredVersion = "player/preferred_version";

constexpr const char* PlayerSelectedMediaSource = "player/selected_media_source";

constexpr const char* PlayerSelectedAudioStream = "player/selected_audio_stream";
constexpr const char* PlayerSelectedSubtitleStream = "player/selected_subtitle_stream";
constexpr const char* PlayerVolNormal = "player/vol_normalization";
constexpr const char* PlayerContinuousPlay = "player/continuous_play";
constexpr const char* PlayerDefaultSpeed = "player/default_speed";
constexpr const char* PlayerDefaultQuality = "player/default_quality";
constexpr const char* PlayerHoverPreviewMode = "player/hover_preview_mode";
constexpr const char* PlayerFastSeek = "player/fast_seek";
constexpr const char* PlayerSeekStep = "player/seek_step";
constexpr const char* PlayerLongPressSeek = "player/long_press_seek";
constexpr const char* PlayerLongPressMode = "player/long_press_mode";
constexpr const char* PlayerLongPressTriggerMs = "player/long_press_trigger_ms";
constexpr const char* PlayerMouseEdgeLongPress =
    "player/mouse_edge_long_press";
constexpr const char* PlayerMediaSwitcherMode =
    "player/media_switcher_mode";
constexpr const char* PlayerClickToPause = "player/click_to_pause";
constexpr const char* PlayerSkipIntro = "player/skip_intro";
constexpr const char* PlayerSkipOutro = "player/skip_outro";
constexpr const char* PlayerIndependentWindow = "player/independent_window";
constexpr const char* PlayerEntryAnimation = "player/entry_animation";
constexpr const char* PlayerPreferMappedFiles = "player/prefer_mapped_files";
constexpr const char* PlayerUseMpvConf = "player/use_mpv_conf";
constexpr const char* PlayerVolumeLevel = "player/volume_level";
constexpr const char* PlayerVolumeMuted = "player/volume_muted";
constexpr const char* PlayerSubtitleFont = "player/subtitle_font";
constexpr const char* PlayerSubtitleDelayMs = "player/subtitle_delay_ms";
constexpr const char* PlayerSubtitleFontSize = "player/subtitle_font_size";
constexpr const char* PlayerSubtitlePosition = "player/subtitle_position";
constexpr const char* PlayerSubtitleOutlineSize =
    "player/subtitle_outline_size";
constexpr const char* PlayerSubtitleShadowOffset =
    "player/subtitle_shadow_offset";
constexpr const char* PlayerSubtitleScale = "player/subtitle_scale";
constexpr const char* PlayerSubtitleAssOverrideEnabled =
    "player/subtitle_ass_override_enabled";
constexpr const char* PlayerSubtitleAssOverrideMode =
    "player/subtitle_ass_override_mode";
constexpr const char* PlayerLastSubtitleDir = "player/last_subtitle_dir";

constexpr const char* PlayerExternalSubtitle = "player/external_subtitle";
constexpr const char* PlayerDanmakuEnabled = "player/danmaku_enabled";
constexpr const char* PlayerDanmakuRenderer = "player/danmaku_renderer";
constexpr const char* PlayerDanmakuOpacity = "player/danmaku_opacity";
constexpr const char* PlayerDanmakuFontScale = "player/danmaku_font_scale";
constexpr const char* PlayerDanmakuFontWeight = "player/danmaku_font_weight";
constexpr const char* PlayerDanmakuOutlineSize =
    "player/danmaku_outline_size";
constexpr const char* PlayerDanmakuShadowOffset =
    "player/danmaku_shadow_offset";
constexpr const char* PlayerDanmakuAreaPercent = "player/danmaku_area_percent";
constexpr const char* PlayerDanmakuDensity = "player/danmaku_density";
constexpr const char* PlayerDanmakuSpeedScale = "player/danmaku_speed_scale";
constexpr const char* PlayerDanmakuOffsetMs = "player/danmaku_offset_ms";
constexpr const char* PlayerDanmakuHideScroll = "player/danmaku_hide_scroll";
constexpr const char* PlayerDanmakuHideTop = "player/danmaku_hide_top";
constexpr const char* PlayerDanmakuHideBottom = "player/danmaku_hide_bottom";
constexpr const char* PlayerDanmakuBlockedKeywords =
    "player/danmaku_blocked_keywords";
constexpr const char* PlayerDanmakuDualSubtitle =
    "player/danmaku_dual_subtitle";




constexpr const char* DanmakuProvider = "danmaku/provider";
constexpr const char* DanmakuProviderBaseUrl = "danmaku/provider_base_url";
constexpr const char* DanmakuProviderAppId = "danmaku/provider_app_id";
constexpr const char* DanmakuProviderAppSecret = "danmaku/provider_app_secret";
constexpr const char* DanmakuServers = "danmaku/servers";
constexpr const char* DanmakuSelectedServer = "danmaku/selected_server";
constexpr const char* DanmakuSourceMode = "danmaku/source_mode";
constexpr const char* DanmakuAutoLoad = "danmaku/auto_load";
constexpr const char* DanmakuAutoMatch = "danmaku/auto_match";
constexpr const char* DanmakuMatchStrategy = "danmaku/match_strategy";
constexpr const char* DanmakuPreferredEndpoint = "danmaku/preferred_endpoint";
constexpr const char* DanmakuResultOrder = "danmaku/result_order";
constexpr const char* DanmakuWithRelated = "danmaku/with_related";
constexpr const char* DanmakuCacheHours = "danmaku/cache_hours";




constexpr const char* ExtPlayerEnable = "ext_player/enable";
constexpr const char* ExtPlayerPath = "ext_player/path";
constexpr const char* ExtPlayerArgs = "ext_player/arguments";
constexpr const char* ExtPlayerDirectStream = "ext_player/direct_stream";
constexpr const char* ExtPlayerQuickPlay = "ext_player/quick_play";
constexpr const char* ExtPlayerUrlReplace = "ext_player/url_replace";
constexpr const char* ExtPlayerDetectedList = "ext_player/detected_list"; 




constexpr const char* SearchHistoryRecords = "search/history_records"; 




constexpr const char* DownloadDirectory = "download/directory";
constexpr const char* DownloadHistoryRecords = "download/history_records";
constexpr const char* DownloadDeleteFileWithRecord =
    "download/delete_file_with_record";
}

#endif 
