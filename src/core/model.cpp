// SPDX-License-Identifier: MIT
#include "core/model.h"

namespace core {

const char* riskLabel(Risk risk)
{
    switch (risk) {
    case Risk::Safe:
        return "Safe";
    case Risk::Caution:
        return "Usually safe";
    case Risk::Review:
        return "Review first";
    }
    return "";
}

const char* riskMeaning(Risk risk)
{
    switch (risk) {
    case Risk::Safe:
        return "Nothing you need is lost. The system recreates or re-downloads it if it is ever needed again.";
    case Risk::Caution:
        return "Nothing personal is lost, but something will be slower or need re-downloading the next time.";
    case Risk::Review:
        return "Could contain something you still want. Look through the list before cleaning.";
    }
    return "";
}

int riskRank(Risk risk)
{
    switch (risk) {
    case Risk::Safe:
        return 0;
    case Risk::Caution:
        return 1;
    case Risk::Review:
        return 2;
    }
    return 0;
}

} // namespace core
