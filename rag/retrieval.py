"""
BM25-style retrieval engine for LSM-RAG.

Uses the inverted index stored in the LSM database to find the most
relevant pages for a user query, then fetches their full text.
"""

import math
from collections import defaultdict

from text_utils import tokenize


def retrieve_pages(query, client, top_k=3):
    """
    Find the top-K most relevant pages for *query* using TF-IDF scoring.

    Returns: list of (page_number, score, page_text)
    """
    total_pages_str = client.get("meta:total_pages")
    if not total_pages_str:
        return []
    total_pages = int(total_pages_str)

    avg_len_str = client.get("meta:avg_page_len")
    avg_page_len = float(avg_len_str) if avg_len_str else 100.0

    query_terms = tokenize(query)
    if not query_terms:
        return []

    page_scores = defaultdict(float)
    k1, b = 1.5, 0.75

    for term in query_terms:
        idx_entry = client.get(f"idx:{term}")
        if not idx_entry:
            continue

        page_freqs = {}
        for item in idx_entry.split(","):
            parts = item.split(":")
            if len(parts) == 2:
                try:
                    page_freqs[int(parts[0])] = int(parts[1])
                except ValueError:
                    continue

        df = len(page_freqs)
        if df == 0:
            continue
        idf = math.log((total_pages - df + 0.5) / (df + 0.5) + 1.0)

        for page_num, freq in page_freqs.items():
            plen_str = client.get(f"pagelen:{page_num:04d}")
            page_len = float(plen_str) if plen_str else avg_page_len
            tf_norm = (freq * (k1 + 1)) / (
                freq + k1 * (1.0 - b + b * page_len / avg_page_len)
            )
            page_scores[page_num] += idf * tf_norm

    ranked = sorted(page_scores.items(), key=lambda x: -x[1])[:top_k]

    results = []
    for page_num, score in ranked:
        text = client.get(f"page:{page_num:04d}")
        results.append((page_num, score, text or ""))

    return results
