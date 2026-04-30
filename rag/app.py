"""
LSM-RAG: Intelligent Document Retrieval System

Main application that ties together:
  - C++ LSM-Tree storage engine (via lsm_server subprocess)
  - PDF ingestion with inverted index
  - BM25 retrieval
  - Llama 3.2 via Ollama for local inference

Usage:
    python rag/app.py                       # default PDF
    python rag/app.py path/to/document.pdf  # custom PDF
"""

import os
import sys
import time

# Ensure sibling modules are importable
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from config import (
    PROJECT_ROOT, LSM_SERVER_EXE, LSMQL_EXE,
    RAG_DATA_DIR, PDF_PATH, OLLAMA_URL, OLLAMA_MODEL, TOP_K_PAGES,
)
from lsm_client import LSMClient
from ingest import ingest_pdf
from retrieval import retrieve_pages
from llm_client import check_ollama, has_model, stream_generate


def print_banner():
    print("""
============================================================
    __    _____ __  ___       ____  ___   ______
   / /   / ___//  |/  /      / __ \\/   | / ____/
  / /    \\__ \\/ /|_/ /_____ / /_/ / /| |/ / __
 / /___ ___/ / /  / /_____// _, _/ ___ / /_/ /
/_____//____/_/  /_/      /_/ |_/_/  |_\\____/

  Intelligent Document Retrieval System
  LSM-Tree Engine + Llama 3.2 via Ollama
============================================================""")


def is_ingested():
    """Quick check: does the data directory have SSTable files?"""
    if not os.path.isdir(RAG_DATA_DIR):
        return False
    return any(f.endswith(".sst") or f.endswith(".log")
               for f in os.listdir(RAG_DATA_DIR))


def build_prompt(context, question):
    return f"""You are a knowledgeable teaching assistant. Answer the question using ONLY the textbook content provided below. Be thorough and clear. If the provided text does not contain the answer, say "This topic is not covered in the provided pages."

=== TEXTBOOK CONTENT ===
{context}
=== END OF CONTENT ===

QUESTION: {question}

ANSWER (based strictly on the textbook above):"""


def main():
    print_banner()

    pdf_path = sys.argv[1] if len(sys.argv) > 1 else PDF_PATH

    # --- Prerequisite checks ---
    if not os.path.isfile(LSM_SERVER_EXE):
        print("  ERROR: C++ binaries not found.")
        print(f"  Expected: {LSM_SERVER_EXE}")
        print()
        print("  Build the project first:")
        print("    cmake -S . -B build")
        print("    cmake --build build")
        return

    if not os.path.isfile(pdf_path):
        print(f"  ERROR: PDF not found at:")
        print(f"    {pdf_path}")
        print()
        print("  Provide a path: python rag/app.py <path-to-pdf>")
        return

    ollama_ok = check_ollama(OLLAMA_URL)
    if not ollama_ok:
        print("  WARNING: Ollama is not running at", OLLAMA_URL)
        print("  To use LLM features, start Ollama:")
        print("    1. Open a new terminal")
        print("    2. Run: ollama serve")
        print("    3. In another terminal: ollama pull llama3.2")
        print()
        print("  Continuing without LLM (retrieval-only mode)...")
        print()

    if ollama_ok and not has_model(OLLAMA_MODEL, OLLAMA_URL):
        print(f"  WARNING: Model '{OLLAMA_MODEL}' not found locally.")
        print(f"  Pull it with: ollama pull {OLLAMA_MODEL}")
        print()

    # --- Ingestion ---
    if not is_ingested():
        print(f"  First run: ingesting PDF into LSM database...")
        print(f"  PDF: {os.path.basename(pdf_path)}")
        print()
        ok = ingest_pdf(pdf_path, LSMQL_EXE, RAG_DATA_DIR)
        if not ok:
            print("  Ingestion failed. Exiting.")
            return
        print()

    # --- Start the LSM query server ---
    print("  Starting LSM query server...")
    try:
        client = LSMClient(LSM_SERVER_EXE, RAG_DATA_DIR)
    except Exception as e:
        print(f"  ERROR: Could not start LSM server: {e}")
        return

    total_pages = client.get("meta:total_pages") or "?"
    doc_name = client.get("meta:doc_name") or os.path.basename(pdf_path)

    print(f"  Book   : {doc_name} ({total_pages} pages indexed)")
    if ollama_ok:
        print(f"  Model  : {OLLAMA_MODEL} via Ollama")
    else:
        print(f"  Model  : OFFLINE (retrieval-only mode)")
    print(f"  Engine : Custom LSM-Tree (C++)")
    print()
    print("  Commands:")
    print("    - Ask any question about the book")
    print("    - 'stats'  : show database statistics")
    print("    - 'search <query>' : retrieval only (no LLM)")
    print("    - 'quit'   : exit")
    print()

    # --- Chat loop ---
    while True:
        try:
            query = input("You: ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            break

        if not query:
            continue
        if query.lower() in ("quit", "exit", "q"):
            break

        if query.lower() == "stats":
            r = client.show_stats()
            if r.get("ok") and r.get("info"):
                print()
                for label, val in r["info"]:
                    print(f"  {label:.<30s} {val}")
                print()
            continue

        search_only = False
        if query.lower().startswith("search "):
            query = query[7:].strip()
            search_only = True

        # --- Retrieve ---
        t0 = time.time()
        print("\n  [Searching LSM index...]")
        pages = retrieve_pages(query, client, TOP_K_PAGES)
        search_ms = (time.time() - t0) * 1000

        if not pages:
            print(f"  No relevant pages found. ({search_ms:.0f}ms)")
            print("  Try different keywords.\n")
            continue

        page_nums = [p[0] + 1 for p in pages]
        print(f"  Found {len(pages)} relevant pages: {page_nums}  ({search_ms:.0f}ms)")

        # Build context from retrieved pages
        context = ""
        for page_num, score, text in pages:
            snippet = text[:3000] if len(text) > 3000 else text
            context += f"\n--- Page {page_num + 1} ---\n{snippet}\n"

        if search_only or not ollama_ok:
            print()
            for page_num, score, text in pages:
                print(f"  === Page {page_num + 1} (relevance: {score:.2f}) ===")
                preview = text[:500].strip()
                for line in preview.split("\n"):
                    print(f"    {line}")
                print(f"    ...")
                print()
            continue

        # --- Generate with LLM ---
        prompt = build_prompt(context, query)
        print(f"\n  [Generating response with {OLLAMA_MODEL}...]\n")
        print("Assistant: ", end="", flush=True)

        try:
            for token in stream_generate(prompt, OLLAMA_MODEL, OLLAMA_URL):
                print(token, end="", flush=True)
            print()
        except Exception as e:
            print(f"\n  LLM Error: {e}")
            print("  Make sure Ollama is running: ollama serve")

        # --- Sources ---
        print(f"\n  Sources:")
        for page_num, score, text in pages:
            preview = text[:80].replace("\n", " ").strip()
            print(f"    - Page {page_num + 1} (score: {score:.1f}): "
                  f'"{preview}..."')
        print()

    # --- Cleanup ---
    client.close()
    print("Goodbye!")


if __name__ == "__main__":
    main()
