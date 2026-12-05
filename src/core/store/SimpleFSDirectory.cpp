/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2009-2014 Alan Wright. All rights reserved.
// Distributable under the terms of either the Apache License (Version 2.0)
// or the GNU Lesser General Public License.
/////////////////////////////////////////////////////////////////////////////

#include "LuceneInc.h"
#include <boost/filesystem/fstream.hpp>
#include "SimpleFSDirectory.h"
#include "_SimpleFSDirectory.h"
#include "IndexOutput.h"
#include "FileReader.h"
#include "FileUtils.h"
#include "StringUtils.h"

namespace Lucene {

// One file stream can only read at one position at a time. Instead of making the clones of an
// input take turns on a single stream, each file keeps a few streams and a read borrows a free one,
// opening another only when all are in use.
struct InputFile::Stream {
    Stream(const String& path) : file(path, std::ios::binary | std::ios::in), position(0) {
    }
    boost::filesystem::ifstream file;
    int64_t position;
};

SimpleFSDirectory::SimpleFSDirectory(const String& path, const LockFactoryPtr& lockFactory) : FSDirectory(path, lockFactory) {
}

SimpleFSDirectory::~SimpleFSDirectory() {
}

IndexOutputPtr SimpleFSDirectory::createOutput(const String& name) {
    initOutput(name);
    return newLucene<SimpleFSIndexOutput>(FileUtils::joinPath(directory, name));
}

IndexInputPtr SimpleFSDirectory::openInput(const String& name) {
    return FSDirectory::openInput(name);
}

IndexInputPtr SimpleFSDirectory::openInput(const String& name, int32_t bufferSize) {
    ensureOpen();
    return newLucene<SimpleFSIndexInput>(FileUtils::joinPath(directory, name), bufferSize, getReadChunkSize());
}

const int32_t InputFile::FILE_EOF = FileReader::FILE_EOF;
const int32_t InputFile::FILE_ERROR = FileReader::FILE_ERROR;

InputFile::InputFile(const String& path) : path(path), closed(false) {
    Stream* stream = new Stream(path);
    if (!stream->file.is_open()) {
        delete stream;
        boost::throw_exception(FileNotFoundException(path));
    }
    streams[0] = stream;
    for (int32_t i = 1; i < MAX_STREAMS; ++i) {
        streams[i] = NULL;
    }
    length = FileUtils::fileLength(path);
}

InputFile::~InputFile() {
    close();
}

int64_t InputFile::getLength() {
    return length;
}

int32_t InputFile::read(uint8_t* b, int32_t offset, int32_t length, int64_t position) {
    Stream* stream = NULL;
    for (int32_t i = 0; i < MAX_STREAMS && !stream; ++i) {
        stream = streams[i].exchange(NULL);
    }
    if (!stream) {
        stream = new Stream(path);
    }

    int32_t result = FILE_ERROR;
    if (stream->file.is_open()) {
        stream->file.clear();
        if (stream->position != position) {
            stream->file.seekg((std::streamoff)position);
        }
        stream->file.read((char*)b + offset, length);
        int32_t readCount = (int32_t)stream->file.gcount();
        stream->position = readCount > 0 ? position + readCount : -1;
        if (readCount > 0) {
            result = readCount;
        } else if (stream->file.eof()) {
            result = FILE_EOF;
        }
    }

    // put the stream back, or delete it if every slot is taken or the file was closed meanwhile
    for (int32_t i = 0; i < MAX_STREAMS && stream && !closed; ++i) {
        Stream* empty = NULL;
        if (streams[i].compare_exchange_strong(empty, stream)) {
            stream = closed ? streams[i].exchange(NULL) : NULL;
        }
    }
    delete stream;
    return result;
}

void InputFile::close() {
    closed = true;
    for (int32_t i = 0; i < MAX_STREAMS; ++i) {
        delete streams[i].exchange(NULL);
    }
}

bool InputFile::isValid() {
    return !closed;
}

SimpleFSIndexInput::SimpleFSIndexInput() {
    this->chunkSize = 0;
    this->isClone = false;
}

SimpleFSIndexInput::SimpleFSIndexInput(const String& path, int32_t bufferSize, int32_t chunkSize) : BufferedIndexInput(bufferSize) {
    this->file = newLucene<InputFile>(path);
    this->path = path;
    this->chunkSize = chunkSize;
    this->isClone = false;
}

SimpleFSIndexInput::~SimpleFSIndexInput() {
}

void SimpleFSIndexInput::readInternal(uint8_t* b, int32_t offset, int32_t length) {
    // No lock: clones share the file, but each read passes its own position.
    int64_t position = getFilePointer();
    int32_t total = 0;

    while (total < length) {
        int32_t readLength = total + chunkSize > length ? length - total : chunkSize;

        int32_t i = file->read(b, offset + total, readLength, position + total);
        if (i == InputFile::FILE_EOF) {
            boost::throw_exception(IOException(L"Read past EOF"));
        }
        if (i == InputFile::FILE_ERROR) {
            boost::throw_exception(IOException(L"Read failed: " + path));
        }
        total += i;
    }
}

void SimpleFSIndexInput::seekInternal(int64_t pos) {
}

int64_t SimpleFSIndexInput::length() {
    return file->getLength();
}

void SimpleFSIndexInput::close() {
    if (!isClone) {
        file->close();
    }
}

bool SimpleFSIndexInput::isValid() {
    return file->isValid();
}

LuceneObjectPtr SimpleFSIndexInput::clone(const LuceneObjectPtr& other) {
    LuceneObjectPtr clone = BufferedIndexInput::clone(other ? other : newLucene<SimpleFSIndexInput>());
    SimpleFSIndexInputPtr cloneIndexInput(boost::dynamic_pointer_cast<SimpleFSIndexInput>(clone));
    cloneIndexInput->path = path;
    cloneIndexInput->file = file;
    cloneIndexInput->chunkSize = chunkSize;
    cloneIndexInput->isClone = true;
    return cloneIndexInput;
}

OutputFile::OutputFile(const String& path) {
    this->path = path;
    file = newInstance<boost::filesystem::ofstream>(path, std::ios::binary | std::ios::out);
}

OutputFile::~OutputFile() {
}

bool OutputFile::write(const uint8_t* b, int32_t offset, int32_t length) {
    if (!file->is_open()) {
        return false;
    }
    try {
        file->write((char*)b + offset, length);
        return file->good();
    } catch (...) {
        return false;
    }
}

void OutputFile::close() {
    file.reset();
}

void OutputFile::setPosition(int64_t position) {
    file->seekp((std::streamoff)position);
    if (!file->good()) {
        boost::throw_exception(IOException());
    }
}

int64_t OutputFile::getLength() {
    return FileUtils::fileLength(path);
}

void OutputFile::setLength(int64_t length) {
    FileUtils::setFileLength(path, length);
}

void OutputFile::flush() {
    if (file->is_open()) {
        file->flush();
    }
}

bool OutputFile::isValid() {
    return (file && file->is_open() && file->good());
}

SimpleFSIndexOutput::SimpleFSIndexOutput(const String& path) {
    file = newLucene<OutputFile>(path);
    isOpen = true;
}

SimpleFSIndexOutput::~SimpleFSIndexOutput() {
}

void SimpleFSIndexOutput::flushBuffer(const uint8_t* b, int32_t offset, int32_t length) {
    file->write(b, offset, length);
    file->flush();
}

void SimpleFSIndexOutput::close() {
    if (isOpen) {
        BufferedIndexOutput::close();
        file.reset();
        isOpen = false;
    }
}

void SimpleFSIndexOutput::seek(int64_t pos) {
    BufferedIndexOutput::seek(pos);
    file->setPosition(pos);
}

int64_t SimpleFSIndexOutput::length() {
    return file->getLength();
}

void SimpleFSIndexOutput::setLength(int64_t length) {
    file->setLength(length);
}

}
