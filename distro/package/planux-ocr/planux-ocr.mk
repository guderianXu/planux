# Only the native ONNX Runtime CPU library is extracted from the x86-64 wheel.
PLANUX_OCR_VERSION = 1.22.0
PLANUX_OCR_SITE = https://files.pythonhosted.org/packages/7a/d5/aa83d084d05bc8f6cf8b74b499c77431ffd6b7075c761ec48ec0c161a47f
PLANUX_OCR_SOURCE = onnxruntime-$(PLANUX_OCR_VERSION)-cp311-cp311-manylinux_2_27_x86_64.manylinux_2_28_x86_64.whl
PLANUX_OCR_HEADERS = onnxruntime_c_api.h onnxruntime_cxx_api.h onnxruntime_cxx_inline.h onnxruntime_float16.h
PLANUX_OCR_MODELS = https://www.modelscope.cn/models/RapidAI/RapidOCR/resolve/v3.10.0/onnx/PP-OCRv5
PLANUX_OCR_EXTRA_DOWNLOADS = $(addprefix https://raw.githubusercontent.com/microsoft/onnxruntime/v$(PLANUX_OCR_VERSION)/include/onnxruntime/core/session/,$(PLANUX_OCR_HEADERS)) \
	$(PLANUX_OCR_MODELS)/det/ch_PP-OCRv5_det_mobile.onnx \
	$(PLANUX_OCR_MODELS)/rec/ch_PP-OCRv5_rec_mobile.onnx \
	https://raw.githubusercontent.com/PaddlePaddle/PaddleOCR/v3.0.0/LICENSE
PLANUX_OCR_LICENSE = MIT (ONNX Runtime), Apache-2.0 (PaddleOCR)
PLANUX_OCR_LICENSE_FILES = onnxruntime/LICENSE onnxruntime/ThirdPartyNotices.txt LICENSE
PLANUX_OCR_DEPENDENCIES = qt6base host-pkgconf host-python3
PLANUX_OCR_DEST = $(TARGET_DIR)/usr/libexec/planux-ocr

define PLANUX_OCR_EXTRACT_CMDS
	$(HOST_DIR)/bin/python3 -m zipfile -e $(PLANUX_OCR_DL_DIR)/$(PLANUX_OCR_SOURCE) $(@D)
	cp $(addprefix $(PLANUX_OCR_DL_DIR)/,$(PLANUX_OCR_HEADERS) LICENSE) $(@D)/
endef

define PLANUX_OCR_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(TARGET_CONFIGURE_OPTS) $(TARGET_CXX) $(TARGET_CXXFLAGS) -std=c++20 -fPIC -I$(@D) \
		$(BR2_EXTERNAL_PLANUX_PATH)/package/planux-ocr/main.cpp $(TARGET_LDFLAGS) \
		`$(PKG_CONFIG_HOST_BINARY) --cflags --libs Qt6Gui` \
		$(@D)/onnxruntime/capi/libonnxruntime.so.$(PLANUX_OCR_VERSION) -Wl,-rpath,'$$ORIGIN' -o $(@D)/planux-ocr
endef

define PLANUX_OCR_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/planux-ocr $(PLANUX_OCR_DEST)/planux-ocr
	$(INSTALL) -m 0755 $(@D)/onnxruntime/capi/libonnxruntime.so.$(PLANUX_OCR_VERSION) $(PLANUX_OCR_DEST)/libonnxruntime.so.1
	$(INSTALL) -m 0644 $(PLANUX_OCR_DL_DIR)/ch_PP-OCRv5_det_mobile.onnx $(PLANUX_OCR_DEST)/det.onnx
	$(INSTALL) -m 0644 $(PLANUX_OCR_DL_DIR)/ch_PP-OCRv5_rec_mobile.onnx $(PLANUX_OCR_DEST)/rec.onnx
	cd $(@D) && for f in $(PLANUX_OCR_LICENSE_FILES); do \
		$(INSTALL) -D -m 0644 $$f $(TARGET_DIR)/usr/share/licenses/planux-ocr/$$f || exit 1; done
endef

$(eval $(generic-package))
