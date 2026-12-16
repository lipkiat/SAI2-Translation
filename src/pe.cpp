#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdlib>
#include "pe.h"

static void* LoadFileData(const wchar_t* path, size_t* size)
{
	void* data = NULL;
	LARGE_INTEGER fileSize;
	DWORD bytesRead;
	size_t remainingSize;
	char* ptr;
	const size_t chunkSize = 1 << 31; // 2GB
	DWORD currentChunkSize;
	HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN | FILE_ATTRIBUTE_NORMAL, NULL);
	if (hFile == INVALID_HANDLE_VALUE) {
		return NULL;
	}
	do {
		if (!GetFileSizeEx(hFile, &fileSize)) {
			break;
		}
		remainingSize = (size_t)fileSize.QuadPart;
		*size = remainingSize;
		data = malloc(remainingSize);
		if (!data) {
			break;
		}
		ptr = (char*)data;
		while (remainingSize > 0) {
			currentChunkSize = (DWORD)min(chunkSize, remainingSize);
			if (!ReadFile(hFile, ptr, currentChunkSize, &bytesRead, NULL)) {
				free(data);
				data = NULL;
				break;
			}
			ptr += bytesRead;
			remainingSize -= bytesRead;
		}
	} while(FALSE);
	CloseHandle(hFile);
	return data;
}

static bool SaveFileData(const wchar_t* path, void* data, size_t size)
{
	HANDLE hFile = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (hFile == INVALID_HANDLE_VALUE)
        return FALSE;
	DWORD bytesWritten;
    size_t offset = 0;
    bool result = true;
    while (offset < size)
    {
        const DWORD chunk = (DWORD)min(size - offset, 1 << 31);
        result = WriteFile(hFile, (BYTE*)data + offset, chunk, &bytesWritten, NULL);
        if (!result)
            break;
        offset += bytesWritten;
    }
	CloseHandle(hFile);
	return result;
}


bool LoadPE(PE_HANDLE hPE, uint8_t* fileData, size_t fileSize)
{
	PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)fileData;
	if (fileSize < sizeof(IMAGE_DOS_HEADER))
        return FALSE;
	if (IMAGE_DOS_SIGNATURE != dos->e_magic)
		return FALSE;
	size_t offset = dos->e_lfanew;
	PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((size_t)fileData + offset);
	if (fileSize < offset +  sizeof(IMAGE_NT_HEADERS))
        return FALSE;
	if (IMAGE_NT_SIGNATURE != nt->Signature)
		return FALSE;
#ifdef _WIN64
	if (IMAGE_FILE_MACHINE_AMD64 != nt->FileHeader.Machine) return FALSE;
#else
	if (IMAGE_FILE_MACHINE_I386 != nt->FileHeader.Machine) return FALSE;
#endif

	offset += FIELD_OFFSET(IMAGE_NT_HEADERS, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
	if (fileSize < offset)
        return FALSE;
	hPE->ImageSize = nt->OptionalHeader.SizeOfImage;
	hPE->buffer = (uint8_t*)VirtualAlloc(NULL, hPE->ImageSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
	if (hPE->buffer == NULL)
		return FALSE;

	// Header
	memcpy(hPE->buffer, fileData, nt->OptionalHeader.SizeOfHeaders);

	// Section
	PIMAGE_SECTION_HEADER sections = (PIMAGE_SECTION_HEADER)((size_t)fileData + offset);
	WORD sectionNumber = nt->FileHeader.NumberOfSections;
	for (WORD i = 0; i < sectionNumber; i++)
	{
		memcpy(hPE->buffer + sections[i].VirtualAddress, fileData + sections[i].PointerToRawData, sections[i].SizeOfRawData);
	}

	hPE->ImageBase = nt->OptionalHeader.ImageBase;
	return TRUE;
}

uint8_t* SavePE(PE_HANDLE hPE, size_t* size)
{
	PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hPE->buffer;
	PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((uint8_t*)hPE->buffer + dos->e_lfanew);
	dos->e_magic = IMAGE_DOS_SIGNATURE;
	nt->Signature = IMAGE_NT_SIGNATURE;
	PIMAGE_DATA_DIRECTORY pDir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
	pDir->VirtualAddress = 0;
	pDir->Size = 0;

	// 计算文件大小
	DWORD fileSize = nt->OptionalHeader.SizeOfHeaders;
	WORD nSections = nt->FileHeader.NumberOfSections;
	IMAGE_SECTION_HEADER *pSec = IMAGE_FIRST_SECTION(nt);
	for (WORD i = 0; i < nSections; ++i)
	{
		DWORD end = pSec[i].PointerToRawData + pSec[i].SizeOfRawData;
		if (end > fileSize) fileSize = end;
	}
	*size = fileSize;

	uint8_t* fileBuffer = (uint8_t*)malloc(fileSize);
	if(fileBuffer)
	{
		memset(fileBuffer, 0, fileSize);

		// Copy the file header
		memcpy(fileBuffer, hPE->buffer, nt->OptionalHeader.SizeOfHeaders);

		// Copy each section back
		for (WORD i = 0; i < nSections; ++i, ++pSec)
		{
			memcpy(fileBuffer + pSec->PointerToRawData, hPE->buffer + pSec->VirtualAddress, pSec->SizeOfRawData);
		}
	}
	return fileBuffer;
}

void ClosePE(PE_HANDLE hPE)
{
    if (hPE->buffer)
	    VirtualFree(hPE->buffer, 0, MEM_RELEASE);
	hPE->buffer = NULL;
}

bool LoadPEFile(PE_HANDLE hPE, const wchar_t* fileName)
{
	size_t fileSize;
	uint8_t* fileData = (uint8_t*)LoadFileData(fileName, &fileSize);
	if (!fileData)
	{
		return FALSE;
	}
	bool result = LoadPE(hPE, fileData, fileSize);
	free(fileData);
	return result;
}

bool SavePEFile(PE_HANDLE hPE, const wchar_t* fileName)
{
	size_t fileSize;
	uint8_t* fileData = SavePE(hPE, &fileSize);
	if (!fileData)
	{
		return FALSE;
	}
	bool result = SaveFileData(fileName, fileData, fileSize);
	free(fileData);
	return result;
}

PE_IMAGE::~PE_IMAGE()
{
    ClosePE(this);
}

uintptr_t ToBufferAddress(PE_HANDLE hPE, uintptr_t Address)
{
	Address -= hPE->ImageBase;
	if (Address > hPE->ImageSize) {
		return NULL;
	}
	return Address + (uintptr_t)hPE->buffer;
}

uintptr_t ToVirtualAddress(PE_HANDLE hPE, uintptr_t Address)
{
	Address -= (uintptr_t)hPE->buffer;
	if (Address > hPE->ImageSize) {
		return NULL;
	}
	return Address + hPE->ImageBase;
}
