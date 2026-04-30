"""
Ollama / Llama 3.2 client for LSM-RAG.

Talks to the Ollama REST API at localhost:11434 for local LLM inference.
Supports both streaming and non-streaming generation.
"""

import json
import requests


def check_ollama(url="http://localhost:11434"):
    """Return True if Ollama is reachable."""
    try:
        r = requests.get(f"{url}/api/tags", timeout=5)
        return r.status_code == 200
    except Exception:
        return False


def list_models(url="http://localhost:11434"):
    """Return a list of locally available model names."""
    try:
        r = requests.get(f"{url}/api/tags", timeout=5)
        r.raise_for_status()
        return [m["name"] for m in r.json().get("models", [])]
    except Exception:
        return []


def has_model(model, url="http://localhost:11434"):
    """Check if a specific model is pulled locally."""
    models = list_models(url)
    return any(model in m for m in models)


def stream_generate(prompt, model="llama3.2", url="http://localhost:11434"):
    """
    Stream tokens from Ollama. Yields individual text chunks as they arrive.
    """
    response = requests.post(
        f"{url}/api/generate",
        json={
            "model": model,
            "prompt": prompt,
            "stream": True,
            "options": {"temperature": 0.3, "num_predict": 1024},
        },
        stream=True,
        timeout=180,
    )
    response.raise_for_status()

    for line in response.iter_lines():
        if line:
            data = json.loads(line)
            if "response" in data:
                yield data["response"]
            if data.get("done"):
                break


def generate(prompt, model="llama3.2", url="http://localhost:11434"):
    """Non-streaming generation. Returns the full response text."""
    response = requests.post(
        f"{url}/api/generate",
        json={
            "model": model,
            "prompt": prompt,
            "stream": False,
            "options": {"temperature": 0.3, "num_predict": 1024},
        },
        timeout=180,
    )
    response.raise_for_status()
    return response.json().get("response", "")
