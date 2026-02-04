/*
 * recorder.h
 *
 *  Created on: Jan 16, 2026
 *      Author: MSI
 */

#ifndef INC_RECORDER_H_
#define INC_RECORDER_H_

#pragma once
#include <cstdint>

class Recorder {
public:
    int32_t* buffer;
    uint32_t size;

    Recorder(int32_t* buf, uint32_t sz)
        : buffer(buf), size(sz) {}

    inline int32_t get(uint32_t index) const {
        if (index >= size) return 0;
        return buffer[index];
    }
};





#endif /* INC_RECORDER_H_ */
