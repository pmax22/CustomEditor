// Editor-only folders of layer groups.
//
// Folders only exist in the editor. They are never written to the map file, so maps stay fully
// compatible with vanilla DDNet. They are stored in a sidecar JSON file next to the map
// ("<mapname>.map.editor.json"), which is loaded together with the map if it exists.

#include "layer_group.h"
#include "map.h"

#include <base/io.h>
#include <base/log.h>
#include <base/str.h>

#include <engine/shared/json.h>
#include <engine/shared/jsonwriter.h>
#include <engine/storage.h>

#include <game/editor/editor.h>

#include <algorithm>
#include <set>

static constexpr int GROUP_FOLDERS_SIDECAR_VERSION = 1;

CGroupFolder *CEditorMap::FindGroupFolder(int Id) const
{
	if(Id < 0)
		return nullptr;
	for(const auto &pFolder : m_vpGroupFolders)
	{
		if(pFolder->m_Id == Id)
			return pFolder.get();
	}
	return nullptr;
}

std::shared_ptr<CGroupFolder> CEditorMap::NewGroupFolder(const char *pName, int ParentId)
{
	std::shared_ptr<CGroupFolder> pFolder = std::make_shared<CGroupFolder>();
	pFolder->m_Id = m_NextGroupFolderId++;
	pFolder->m_ParentId = FindGroupFolder(ParentId) != nullptr ? ParentId : -1;
	str_copy(pFolder->m_aName, pName);
	pFolder->m_Collapse = false;
	m_vpGroupFolders.push_back(pFolder);
	OnModify();
	return pFolder;
}

void CEditorMap::DeleteGroupFolder(int Id)
{
	const CGroupFolder *pFolder = FindGroupFolder(Id);
	if(pFolder == nullptr)
		return;
	const int ParentId = pFolder->m_ParentId;

	// move contents (groups and sub-folders) to the parent folder
	for(const auto &pGroup : m_vpGroups)
	{
		if(pGroup->m_FolderId == Id)
			pGroup->m_FolderId = ParentId;
	}
	for(const auto &pOther : m_vpGroupFolders)
	{
		if(pOther->m_ParentId == Id)
			pOther->m_ParentId = ParentId;
	}
	m_vpGroupFolders.erase(std::remove_if(m_vpGroupFolders.begin(), m_vpGroupFolders.end(), [Id](const std::shared_ptr<CGroupFolder> &pOther) { return pOther->m_Id == Id; }), m_vpGroupFolders.end());
	OnModify();
}

bool CEditorMap::IsGroupFolderAncestor(int AncestorId, int Id) const
{
	// also true if AncestorId == Id
	const std::vector<int> vChain = GroupFolderChain(Id);
	return std::ranges::any_of(vChain, [AncestorId](int Current) { return Current == AncestorId; });
}

bool CEditorMap::SetGroupFolderParent(int Id, int ParentId)
{
	CGroupFolder *pFolder = FindGroupFolder(Id);
	if(pFolder == nullptr)
		return false;
	if(ParentId != -1 && (FindGroupFolder(ParentId) == nullptr || IsGroupFolderAncestor(Id, ParentId)))
		return false; // would create a cycle
	if(pFolder->m_ParentId == ParentId)
		return true;
	pFolder->m_ParentId = ParentId;
	OnModify();
	return true;
}

std::vector<int> CEditorMap::GroupFolderChain(int Id) const
{
	std::vector<int> vChain;
	const CGroupFolder *pFolder = FindGroupFolder(Id);
	while(pFolder != nullptr)
	{
		// guard against cycles in broken data
		if(std::find(vChain.begin(), vChain.end(), pFolder->m_Id) != vChain.end())
			break;
		vChain.push_back(pFolder->m_Id);
		pFolder = FindGroupFolder(pFolder->m_ParentId);
	}
	std::reverse(vChain.begin(), vChain.end());
	return vChain;
}

int CEditorMap::GroupFolderDepth(int Id) const
{
	return GroupFolderChain(Id).size();
}

bool CEditorMap::IsGroupFolderHidden(int Id) const
{
	const std::vector<int> vChain = GroupFolderChain(Id);
	return std::ranges::any_of(vChain, [this](int Current) { return FindGroupFolder(Current)->m_Collapse; });
}

bool CEditorMap::IsGroupHiddenByFolder(const CLayerGroup &Group) const
{
	return IsGroupFolderHidden(Group.m_FolderId);
}

void CEditorMap::ExpandGroupFolders(const CLayerGroup &Group) const
{
	for(int Current : GroupFolderChain(Group.m_FolderId))
		FindGroupFolder(Current)->m_Collapse = false;
}

int CEditorMap::NumGroupsInFolder(int Id, bool Recursive) const
{
	int Num = 0;
	for(const auto &pGroup : m_vpGroups)
	{
		if(Recursive ? IsGroupFolderAncestor(Id, pGroup->m_FolderId) : pGroup->m_FolderId == Id)
			Num++;
	}
	return Num;
}

void CEditorMap::SortedGroupFolders(std::vector<std::pair<CGroupFolder *, int>> &vResult) const
{
	vResult.clear();
	std::set<int> Visited;
	const std::function<void(int, int)> Visit = [&](int ParentId, int Depth) {
		for(const auto &pFolder : m_vpGroupFolders)
		{
			const int EffectiveParent = FindGroupFolder(pFolder->m_ParentId) != nullptr ? pFolder->m_ParentId : -1;
			if(EffectiveParent != ParentId || Visited.contains(pFolder->m_Id))
				continue;
			Visited.insert(pFolder->m_Id);
			vResult.emplace_back(pFolder.get(), Depth);
			Visit(pFolder->m_Id, Depth + 1);
		}
	};
	Visit(-1, 0);
}

void CEditorMap::GroupFoldersSidecarPath(const char *pMapFilename, char *pBuffer, int BufferSize)
{
	str_format(pBuffer, BufferSize, "%s.editor.json", pMapFilename);
}

void CEditorMap::SaveGroupFolders(const char *pMapFilename, const FErrorHandler &ErrorHandler)
{
	char aPath[IO_MAX_PATH_LENGTH];
	GroupFoldersSidecarPath(pMapFilename, aPath, sizeof(aPath));

	bool AnyCollapsedGroup = false;
	for(const auto &pGroup : m_vpGroups)
		AnyCollapsedGroup |= pGroup->m_Collapse;

	if(m_vpGroupFolders.empty() && !AnyCollapsedGroup)
	{
		// Nothing to store: remove a stale sidecar file, unless loading it failed
		// (in that case we keep it so the user can fix it by hand).
		if(!m_GroupFoldersLoadFailed)
			Editor()->Storage()->RemoveFile(aPath, IStorage::TYPE_SAVE);
		return;
	}

	IOHANDLE File = Editor()->Storage()->OpenFile(aPath, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(!File)
	{
		char aBuf[IO_MAX_PATH_LENGTH + 64];
		str_format(aBuf, sizeof(aBuf), "Error: Failed to open file '%s' for writing the group folders.", aPath);
		ErrorHandler(aBuf);
		return;
	}

	{
		CJsonFileWriter Writer(File); // closes the file when destroyed
		Writer.BeginObject();
		Writer.WriteAttribute("version");
		Writer.WriteIntValue(GROUP_FOLDERS_SIDECAR_VERSION);

		Writer.WriteAttribute("folders");
		Writer.BeginArray();
		std::vector<std::pair<CGroupFolder *, int>> vFolders;
		SortedGroupFolders(vFolders);
		for(const auto &[pFolder, Depth] : vFolders)
		{
			Writer.BeginObject();
			Writer.WriteAttribute("id");
			Writer.WriteIntValue(pFolder->m_Id);
			Writer.WriteAttribute("parent");
			Writer.WriteIntValue(FindGroupFolder(pFolder->m_ParentId) != nullptr ? pFolder->m_ParentId : -1);
			Writer.WriteAttribute("name");
			Writer.WriteStrValue(pFolder->m_aName);
			Writer.WriteAttribute("collapsed");
			Writer.WriteBoolValue(pFolder->m_Collapse);
			Writer.EndObject();
		}
		Writer.EndArray();

		// Groups are identified by their index in the map, the name is stored to detect mismatches
		// when the map was modified by another editor.
		Writer.WriteAttribute("groups");
		Writer.BeginArray();
		for(size_t i = 0; i < m_vpGroups.size(); i++)
		{
			const auto &pGroup = m_vpGroups[i];
			const int FolderId = FindGroupFolder(pGroup->m_FolderId) != nullptr ? pGroup->m_FolderId : -1;
			if(FolderId == -1 && !pGroup->m_Collapse)
				continue;
			Writer.BeginObject();
			Writer.WriteAttribute("index");
			Writer.WriteIntValue(i);
			Writer.WriteAttribute("name");
			Writer.WriteStrValue(pGroup->m_aName);
			Writer.WriteAttribute("folder");
			Writer.WriteIntValue(FolderId);
			Writer.WriteAttribute("collapsed");
			Writer.WriteBoolValue(pGroup->m_Collapse);
			Writer.EndObject();
		}
		Writer.EndArray();
		Writer.EndObject();
	}

	m_GroupFoldersLoadFailed = false;
	log_info("editor/save", "Saved group folders to '%s'", aPath);
}

void CEditorMap::LoadGroupFolders(const char *pMapFilename, int StorageType, const FErrorHandler &ErrorHandler)
{
	m_vpGroupFolders.clear();
	m_NextGroupFolderId = 0;
	m_GroupFoldersLoadFailed = false;
	for(const auto &pGroup : m_vpGroups)
		pGroup->m_FolderId = -1;

	char aPath[IO_MAX_PATH_LENGTH];
	GroupFoldersSidecarPath(pMapFilename, aPath, sizeof(aPath));

	void *pFileData;
	unsigned FileSize;
	if(!Editor()->Storage()->ReadFile(aPath, StorageType, &pFileData, &FileSize))
		return; // no sidecar: plain map, nothing to do

	char aError[256] = "";
	json_settings Settings = {};
	json_value *pRoot = JsonParseEx(&Settings, static_cast<const json_char *>(pFileData), FileSize, aError);
	free(pFileData);
	if(pRoot == nullptr || pRoot->type != json_object)
	{
		if(pRoot)
			json_value_free(pRoot);
		m_GroupFoldersLoadFailed = true;
		char aBuf[IO_MAX_PATH_LENGTH + 512];
		str_format(aBuf, sizeof(aBuf), "Warning: Failed to read the group folders file '%s' (%s). The map was loaded without folders.", aPath, aError[0] ? aError : "invalid format");
		ErrorHandler(aBuf);
		return;
	}

	const json_value &Folders = *json_object_get(pRoot, "folders");
	if(Folders.type == json_array)
	{
		for(int i = 0; i < json_array_length(&Folders); i++)
		{
			const json_value &Folder = *json_array_get(&Folders, i);
			const json_value &Id = *json_object_get(&Folder, "id");
			if(Id.type != json_integer || Id.u.integer < 0 || FindGroupFolder(Id.u.integer) != nullptr)
				continue;
			std::shared_ptr<CGroupFolder> pFolder = std::make_shared<CGroupFolder>();
			pFolder->m_Id = Id.u.integer;
			const json_value &Parent = *json_object_get(&Folder, "parent");
			pFolder->m_ParentId = Parent.type == json_integer ? Parent.u.integer : -1;
			const json_value &Name = *json_object_get(&Folder, "name");
			str_copy(pFolder->m_aName, Name.type == json_string ? json_string_get(&Name) : "Folder");
			const json_value &Collapsed = *json_object_get(&Folder, "collapsed");
			pFolder->m_Collapse = Collapsed.type == json_boolean && json_boolean_get(&Collapsed);
			m_vpGroupFolders.push_back(pFolder);
			m_NextGroupFolderId = std::max(m_NextGroupFolderId, pFolder->m_Id + 1);
		}
	}

	// repair invalid parents and cycles
	for(const auto &pFolder : m_vpGroupFolders)
	{
		if(pFolder->m_ParentId != -1 && FindGroupFolder(pFolder->m_ParentId) == nullptr)
			pFolder->m_ParentId = -1;
	}
	for(const auto &pFolder : m_vpGroupFolders)
	{
		std::set<int> Seen;
		CGroupFolder *pCurrent = pFolder.get();
		while(pCurrent != nullptr && pCurrent->m_ParentId != -1)
		{
			Seen.insert(pCurrent->m_Id);
			if(Seen.contains(pCurrent->m_ParentId))
			{
				pCurrent->m_ParentId = -1;
				break;
			}
			pCurrent = FindGroupFolder(pCurrent->m_ParentId);
		}
	}

	int NumMismatches = 0;
	const json_value &Groups = *json_object_get(pRoot, "groups");
	if(Groups.type == json_array)
	{
		for(int i = 0; i < json_array_length(&Groups); i++)
		{
			const json_value &Group = *json_array_get(&Groups, i);
			const json_value &Index = *json_object_get(&Group, "index");
			if(Index.type != json_integer || Index.u.integer < 0 || Index.u.integer >= (json_int_t)m_vpGroups.size())
			{
				NumMismatches++;
				continue;
			}
			const std::shared_ptr<CLayerGroup> &pGroup = m_vpGroups[Index.u.integer];
			const json_value &Name = *json_object_get(&Group, "name");
			if(Name.type == json_string && str_comp(json_string_get(&Name), pGroup->m_aName) != 0)
				NumMismatches++;
			const json_value &FolderId = *json_object_get(&Group, "folder");
			if(FolderId.type == json_integer && FindGroupFolder(FolderId.u.integer) != nullptr)
				pGroup->m_FolderId = FolderId.u.integer;
			const json_value &Collapsed = *json_object_get(&Group, "collapsed");
			if(Collapsed.type == json_boolean)
				pGroup->m_Collapse = json_boolean_get(&Collapsed);
		}
	}
	json_value_free(pRoot);

	if(NumMismatches > 0)
	{
		char aBuf[IO_MAX_PATH_LENGTH + 256];
		str_format(aBuf, sizeof(aBuf), "Warning: The group folders file '%s' does not fully match the map (%d group(s) were renamed, moved or removed outside of this editor). Please check your folders.", aPath, NumMismatches);
		ErrorHandler(aBuf);
	}

	log_info("editor/load", "Loaded %d group folder(s) from '%s'", (int)m_vpGroupFolders.size(), aPath);
}
