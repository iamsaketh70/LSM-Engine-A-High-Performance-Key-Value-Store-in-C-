"""
PDF Ingestion Pipeline for LSM-RAG.

Extracts text from every page of a PDF, builds a BM25-ready inverted index,
and stores everything in the LSM database via LSMQL commands.

Storage schema:
    page:<NNNN>        -> full page text
    pagelen:<NNNN>     -> word count of the page
    idx:<term>         -> <page>:<freq>,<page>:<freq>,...
    meta:total_pages   -> number of pages
    meta:avg_page_len  -> average word count per page
    meta:doc_name      -> original PDF filename
"""

import os
import sys
import time
from collections import defaultdict

import fitz  # PyMuPDF

from text_utils import tokenize, escape_for_lsmql, clean_page_text
from lsm_client import LSMClient


def extract_pdf(pdf_path):
    """Extract text from each page with noise cleaning. Returns list of strings."""
    doc = fitz.open(pdf_path)
    pages = []
    for i in range(len(doc)):
        raw = doc[i].get_text("text", sort=True)
        cleaned = clean_page_text(raw)
        pages.append(cleaned)
    doc.close()
    return pages


def build_inverted_index(pages):
    """
    Build an inverted index mapping each term to {page_num: frequency}.
    Also returns per-page word counts.
    """
    index = defaultdict(lambda: defaultdict(int))
    page_lens = []

    for page_num, text in enumerate(pages):
        tokens = tokenize(text)
        page_lens.append(len(tokens))
        for token in tokens:
            index[token][page_num] += 1

    return dict(index), page_lens


def generate_commands(pages, inv_index, page_lens, pdf_path):
    """Convert extracted data into a list of LSMQL PUT commands."""
    commands = []

    # Store every page
    for i, text in enumerate(pages):
        key = f"page:{i:04d}"
        commands.append(f'PUT "{key}" "{escape_for_lsmql(text)}"')

    # Store page word-counts
    for i, wc in enumerate(page_lens):
        commands.append(f'PUT "pagelen:{i:04d}" "{wc}"')

    # Store inverted index
    for term, page_freqs in inv_index.items():
        entries = ",".join(
            f"{p}:{f}" for p, f in sorted(page_freqs.items())
        )
        commands.append(
            f'PUT "idx:{escape_for_lsmql(term)}" "{escape_for_lsmql(entries)}"'
        )

    # Store metadata
    total_pages = len(pages)
    avg_len = sum(page_lens) / max(total_pages, 1)
    doc_name = os.path.basename(pdf_path)
    commands.append(f'PUT "meta:total_pages" "{total_pages}"')
    commands.append(f'PUT "meta:avg_page_len" "{avg_len:.2f}"')
    commands.append(f'PUT "meta:doc_name" "{escape_for_lsmql(doc_name)}"')

    return commands


def ingest_pdf(pdf_path, lsmql_exe, data_dir):
    """Full ingestion pipeline: extract PDF -> build index -> store in LSM."""
    if not os.path.isfile(pdf_path):
        print(f"  ERROR: PDF not found at {pdf_path}")
        return False

    if not os.path.isfile(lsmql_exe):
        print(f"  ERROR: lsmql.exe not found at {lsmql_exe}")
        print("  Build the C++ project first: cmake --build build")
        return False

    t0 = time.time()

    print("  [1/4] Extracting text from PDF...")
    pages = extract_pdf(pdf_path)
    print(f"         Extracted {len(pages)} pages")

    print("  [2/4] Building inverted index...")
    inv_index, page_lens = build_inverted_index(pages)
    print(f"         Indexed {len(inv_index)} unique terms")

    print("  [3/4] Generating LSMQL commands...")
    commands = generate_commands(pages, inv_index, page_lens, pdf_path)
    print(f"         Generated {len(commands)} commands")

    print("  [4/4] Ingesting into LSM database...")

    def progress(done, total):
        pct = done * 100 // max(total, 1)
        bar = "#" * (pct // 5) + "-" * (20 - pct // 5)
        sys.stdout.write(f"\r         [{bar}] {pct}% ({done}/{total})")
        sys.stdout.flush()
        if done == total:
            sys.stdout.write("\n")

    LSMClient.bulk_ingest(lsmql_exe, data_dir, commands, progress_cb=progress)

    elapsed = time.time() - t0
    print(f"\n  Ingestion complete in {elapsed:.1f}s")
    print(f"  Pages: {len(pages)}  |  Terms: {len(inv_index)}  |  "
          f"DB entries: {len(commands)}")
    return True


# Allow standalone execution: python ingest.py [pdf_path]
if __name__ == "__main__":
    from config import LSMQL_EXE, RAG_DATA_DIR, PDF_PATH

    path = sys.argv[1] if len(sys.argv) > 1 else PDF_PATH
    ingest_pdf(path, LSMQL_EXE, RAG_DATA_DIR)
