LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE    := GangCarFollow
LOCAL_SRC_FILES := main.cpp \
                   mod/aml.cpp \
                   mod/logger.cpp \
                   mod/config.cpp

LOCAL_CPPFLAGS  := -std=c++17 -O2 -Wall -Wextra
LOCAL_LDLIBS    := -llog -ldl

ifeq ($(TARGET_ARCH_ABI),armeabi-v7a)
    LOCAL_CPPFLAGS += -DAML32
else ifeq ($(TARGET_ARCH_ABI),arm64-v8a)
    LOCAL_CPPFLAGS += -DAML64
endif

include $(BUILD_SHARED_LIBRARY)
