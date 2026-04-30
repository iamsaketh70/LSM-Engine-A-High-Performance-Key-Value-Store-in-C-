import os
import platform

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD_DIR = os.path.join(PROJECT_ROOT, "build")
RAG_DATA_DIR = os.path.join(PROJECT_ROOT, "rag_data")

_exe = ".exe" if platform.system() == "Windows" else ""
LSMQL_EXE = os.path.join(BUILD_DIR, "lsmql" + _exe)
LSM_SERVER_EXE = os.path.join(BUILD_DIR, "lsm_server" + _exe)

PDF_PATH = os.path.join(
    os.environ.get("APPDATA", ""),
    "Cursor", "User", "workspaceStorage",
    "e844090d024602cb513af643e667d531", "pdfs",
    "5efbaf03-53e6-4bbb-87fd-45daa3fde350", "ods-python.pdf"
)

OLLAMA_URL = "http://localhost:11434"
OLLAMA_MODEL = "llama3.2"
TOP_K_PAGES = 3
