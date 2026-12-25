// Téléchargement par le système : WinINet sous Windows, qui suit les réglages de proxy de l'utilisateur, libcurl
// sous Linux.
#pragma once

#include "control/HeadphoneLibrary.h"

namespace c1202
{
std::unique_ptr<IWebFetcher> createWebFetcher();
} // namespace c1202
