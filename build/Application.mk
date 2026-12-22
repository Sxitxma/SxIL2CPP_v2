# =============================================================================
# SxIL2CPP_v2 — Android NDK Application Configuration
# =============================================================================
APP_ABI      := arm64-v8a armeabi-v7a x86_64
APP_PLATFORM := android-24
APP_STL      := c++_static
APP_CPPFLAGS := -std=c++20 -fexceptions -frtti
APP_OPTIM    := release
