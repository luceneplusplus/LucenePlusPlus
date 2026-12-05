// Benchmark: many threads searching one shared IndexSearcher.
// Builds a 200k-document index in ./benchidx on the first run, then prints
// searches per second for prefix and term queries at 1 to 16 threads.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>
#include <boost/filesystem.hpp>
#include "LuceneHeaders.h"

using namespace Lucene;

const int DOCS = 200000;
const int WORDS_PER_DOC = 20;
const int SECONDS_PER_RUN = 5;

// 200k random lowercase words of 3 to 9 letters, the same on every run.
std::vector<String> makeVocabulary() {
    std::mt19937 random(42);
    std::vector<String> words(200000);
    for (String& word : words) {
        int length = 3 + random() % 7;
        for (int i = 0; i < length; ++i) {
            word += wchar_t(L'a' + random() % 26);
        }
    }
    return words;
}

// Word i is picked about 1/i as often as the first word, like in real text.
void buildIndex(const String& dir, const std::vector<String>& words) {
    std::vector<double> weights;
    for (size_t i = 1; i <= words.size(); ++i) {
        weights.push_back(1.0 / i);
    }
    std::discrete_distribution<int> pickWord(weights.begin(), weights.end());
    std::mt19937 random(7);

    AnalyzerPtr analyzer = newLucene<StandardAnalyzer>(LuceneVersion::LUCENE_CURRENT);
    IndexWriterPtr writer = newLucene<IndexWriter>(FSDirectory::open(dir), analyzer, true, IndexWriter::MaxFieldLengthUNLIMITED);
    for (int d = 0; d < DOCS; ++d) {
        String text;
        for (int i = 0; i < WORDS_PER_DOC; ++i) {
            text += words[pickWord(random)] + L" ";
        }
        DocumentPtr doc = newLucene<Document>();
        doc->add(newLucene<Field>(L"body", text, Field::STORE_NO, Field::INDEX_ANALYZED));
        writer->addDocument(doc);
    }
    writer->optimize();
    writer->close();
}

// Runs the queries on the given number of threads for SECONDS_PER_RUN.
double searchesPerSecond(const SearcherPtr& searcher, const std::vector<QueryPtr>& queries, int threads) {
    std::atomic<bool> stop(false);
    std::atomic<long> searches(0);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) {
        pool.emplace_back([&, t] {
            for (size_t i = t; !stop; ++i) {
                searcher->search(queries[i % queries.size()], 10);
                ++searches;
            }
        });
    }
    std::this_thread::sleep_for(std::chrono::seconds(SECONDS_PER_RUN));
    stop = true;
    for (std::thread& thread : pool) {
        thread.join();
    }
    return double(searches) / SECONDS_PER_RUN;
}

int main() {
    const String dir = L"benchidx";
    try {
        std::vector<String> words = makeVocabulary();
        if (!boost::filesystem::exists(dir)) {
            std::printf("building index ...\n");
            boost::filesystem::create_directories(dir);
            buildIndex(dir, words);
        }

        // one reader and searcher shared by all threads, as a server would
        SearcherPtr searcher = newLucene<IndexSearcher>(IndexReader::open(FSDirectory::open(dir), true));

        std::vector<QueryPtr> prefixQueries;
        for (const wchar_t* prefix : {L"s", L"ma", L"st", L"re", L"pa", L"co"}) {
            prefixQueries.push_back(newLucene<PrefixQuery>(newLucene<Term>(L"body", prefix)));
        }
        std::vector<QueryPtr> termQueries;
        for (int i = 0; i < 6; ++i) {
            termQueries.push_back(newLucene<TermQuery>(newLucene<Term>(L"body", words[i * 10])));
        }

        std::printf("threads  prefix/s    term/s\n");
        for (int threads : {1, 2, 4, 8, 16}) {
            double prefix = searchesPerSecond(searcher, prefixQueries, threads);
            double term = searchesPerSecond(searcher, termQueries, threads);
            std::printf("%7d %9.0f %9.0f\n", threads, prefix, term);
        }
    } catch (LuceneException& e) {
        std::wprintf(L"error: %ls\n", e.getError().c_str());
        return 1;
    } catch (std::exception& e) {
        std::printf("error: %s\n", e.what());
        return 1;
    }
    return 0;
}
