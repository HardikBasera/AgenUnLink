#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Accumulates raw bytes and emits complete newline-terminated lines, decoding UTF-8 only per complete line. */
	class AGENUNLINKCORE_API FLineFramer
	{
	public:
		explicit FLineFramer(int32 InMaxLineBytes = 8 * 1024 * 1024);

		/**
		 * Appends complete lines found in Bytes to OutLines (empty lines skipped, one trailing '\r' stripped).
		 *
		 * A line's length is the number of bytes before its '\n', a trailing '\r' included. Any line longer
		 * than the maximum makes Push return false, whether its '\n' has arrived or not and however the
		 * stream is split into pushes; a line of exactly the maximum is accepted. Complete lines that precede
		 * the offending line in the same push are still appended to OutLines. The framer is then poisoned:
		 * every later Push returns false and emits nothing.
		 *
		 * Each byte is searched for '\n' once: bytes held from earlier pushes are not searched again.
		 */
		bool Push(TConstArrayView<uint8> Bytes, TArray<FString>& OutLines);

	private:
		/** The start of the line whose '\n' has not arrived yet. Never contains '\n', never exceeds MaxLineBytes. */
		TArray<uint8> Buffer;
		int32 MaxLineBytes;
		bool bPoisoned = false;
	};
}
