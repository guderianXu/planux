# Keep this within the version range supported by nvitop.
PYTHON_NVIDIA_ML_PY_VERSION = 13.615.71
PYTHON_NVIDIA_ML_PY_SOURCE = nvidia_ml_py-$(PYTHON_NVIDIA_ML_PY_VERSION).tar.gz
PYTHON_NVIDIA_ML_PY_SITE = https://files.pythonhosted.org/packages/fd/30/b25216758be3d3e2834825d8193609e2d71c770a8bd7984438c058c90268
PYTHON_NVIDIA_ML_PY_SETUP_TYPE = setuptools
PYTHON_NVIDIA_ML_PY_LICENSE = BSD-3-Clause
PYTHON_NVIDIA_ML_PY_LICENSE_FILES = pynvml.py

$(eval $(python-package))
