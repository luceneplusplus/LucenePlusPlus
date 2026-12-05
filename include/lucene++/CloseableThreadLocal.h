/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2009-2014 Alan Wright. All rights reserved.
// Distributable under the terms of either the Apache License (Version 2.0)
// or the GNU Lesser General Public License.
/////////////////////////////////////////////////////////////////////////////

#ifndef CLOSEABLETHREADLOCAL_H
#define CLOSEABLETHREADLOCAL_H

#include "LuceneThread.h"
#include <boost/thread/locks.hpp>
#include <boost/thread/shared_mutex.hpp>

namespace Lucene {

/// General purpose thread-local map.
template <typename TYPE>
class CloseableThreadLocal : public LuceneObject {
public:
    typedef boost::shared_ptr<TYPE> localDataPtr;
    typedef Map<int64_t, localDataPtr> MapLocalData;

    CloseableThreadLocal() {
        localData = MapLocalData::newInstance();
    }

public:
    // Looked up for every term a search reads, from many threads at once: lookups share the lock,
    // only adding or removing a thread's entry takes it exclusively.
    localDataPtr get() {
        int64_t id = LuceneThread::currentId();
        {
            boost::shared_lock<boost::shared_mutex> lock(mapLock);
            typename MapLocalData::iterator local = localData.find(id);
            if (local != localData.end()) {
                return local->second;
            }
        }
        localDataPtr initial(initialValue());
        if (initial) {
            boost::unique_lock<boost::shared_mutex> lock(mapLock);
            localData.put(id, initial);
        }
        return initial;
    }

    void set(const localDataPtr& data) {
        boost::unique_lock<boost::shared_mutex> lock(mapLock);
        localData.put(LuceneThread::currentId(), data);
    }

    void close() {
        boost::unique_lock<boost::shared_mutex> lock(mapLock);
        localData.remove(LuceneThread::currentId());
    }

protected:
    MapLocalData localData;
    boost::shared_mutex mapLock;

    virtual localDataPtr initialValue() {
        return localDataPtr(); // override
    }
};

}

#endif
