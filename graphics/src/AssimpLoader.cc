/*
 * Copyright (C) 2022 Open Source Robotics Foundation
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 */

#include <cstddef>
#include <memory>
#include <queue>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "gz/common/graphics/Types.hh"
#include "gz/common/AssimpLoader.hh"
#include "gz/common/Console.hh"
#include "gz/common/Image.hh"
#include "gz/common/Material.hh"
#include "gz/common/Mesh.hh"
#include "gz/common/Skeleton.hh"
#include "gz/common/SkeletonAnimation.hh"
#include "gz/common/SubMesh.hh"
#include "gz/common/SystemPaths.hh"
#include "gz/common/Util.hh"

#include <assimp/AssertHandler.h>   // Custom assert handler support
#include <assimp/ColladaMetaData.h>
#include <assimp/GltfMaterial.h>    // GLTF specific material properties
#include <assimp/Importer.hpp>      // C++ importer interface
#include <assimp/postprocess.h>     // Post processing flags
#include <assimp/scene.h>           // Output data structure
#include <assimp/material.h>

// Disable warning for converting double to unsigned char
#ifdef _WIN32
  #pragma warning( disable : 4244 )
#endif

namespace gz
{
namespace common
{

using ImagePtr = std::shared_ptr<Image>;

/// \brief Private data for the AssimpLoader class
class AssimpLoader::Implementation
{
  /// \brief the Assimp importer used to parse meshes
  public: Assimp::Importer importer;

  /// \brief Keep either the full image or just its occlusion channel.
  public: struct CachedImage
  {
    ImagePtr data;
    bool occlusionOnly = false;
  };
  public: mutable std::unordered_map<std::string, CachedImage> imageCache;

  /// \brief Cache for split metallic roughness maps
  public: mutable std::unordered_map<std::string,
          std::pair<ImagePtr, ImagePtr>> splitMapCache;

  /// \brief Texture uses and shared UV0 maps for one glTF import.
  /// Mixed-use red channels are owned by the materials after Load returns.
  public: struct TextureUse
  {
    ImagePtr red;
    bool metallicRoughness = false;
    bool needsFullImage = false;
  };
  public: using TextureUses = std::unordered_map<std::string, TextureUse>;

  /// \brief Path of the mesh being loaded, used to qualify embedded textures
  public: std::string currentMeshPath;

  /// \brief Convert a color from assimp implementation to Gazebo common
  /// \param[in] _color the assimp color to convert
  /// \return the matching math::Color
  public: math::Color ConvertColor(aiColor4D& _color) const;

  /// \brief Convert a matrix from assimp implementation to gz::Math
  /// \param[in] _matrix the assimp matrix to convert
  /// \return the converted math::Matrix4d
  public: math::Matrix4d ConvertTransform(const aiMatrix4x4& _matrix) const;

  /// \brief Convert from assimp to gz::common::Material
  /// \param[in] _scene the assimp scene
  /// \param[in] _matIdx index of the material in the scene
  /// \param[in] _path path where the mesh is located
  /// \param[in,out] _uses Shared texture uses, null outside embedded glTF.
  /// \return pointer to the converted common::Material
  public: MaterialPtr CreateMaterial(const aiScene *_scene,
      unsigned _matIdx, const std::string &_path, TextureUses *_uses) const;

  /// \brief Identify embedded images that must stay available in full color.
  /// \param[in] _scene Imported Assimp scene.
  /// \return Texture uses by embedded path.
  public: static TextureUses CollectTextureUses(const aiScene *_scene);

  /// \brief Check if Assimp material was default created by assimp
  /// \param[in] _assimpMat the assimp material
  /// \param[in] _extension the file extension of the mesh
  /// \return whether the material was default created by assimp
  public: bool IsDefaultMaterial(const aiMaterial* _assimpMat,
                                 const std::string &_extension) const;

  /// \brief Load a texture embedded in a mesh (i.e. for GLB format)
  /// into a gz::common::Image
  /// \param[in] _texture the assimp texture object
  /// \return Pointer to a common::Image containing the texture
  public: ImagePtr LoadEmbeddedTexture(const aiTexture* _texture) const;

  /// \brief Utility function to generate a texture name for both embedded
  /// and external textures
  /// \param[in] _texId the unique identifier for the texture (path or index)
  /// \param[in] _type the type of texture (i.e. Diffuse, Metal)
  /// \return the generated texture name
  public: std::string GenerateTextureName(const std::string &_texId,
                                          const std::string &_type) const;

  /// \brief Function to parse texture information and load it if embedded
  /// \param[in] _scene the assimp scene
  /// \param[in] _texturePath the path where the texture is located
  /// \param[in] _textureName the name of the texture
  /// \param[in] _shouldCache Whether the image should be cached
  /// \param[in] _loadFullTexture Whether to load the full texture into memory
  /// \return a pair containing the name of the texture and a pointer to the
  /// image data, if the texture was loaded in memory
  public: std::pair<std::string, ImagePtr>
          LoadTexture(const aiScene* _scene,
                      const aiString& _texturePath,
                      const std::string& _textureName,
                      bool _shouldCache = true,
                      bool _loadFullTexture = true) const;

  /// \brief Function to split a gltf metallicroughness map into
  /// a metalness and roughness map
  /// \param[in] _img the image to split
  /// \return a pair of image pointers with the first being the metalness
  /// map and the second being the roughness map
  public: std::pair<ImagePtr, ImagePtr>
          SplitMetallicRoughnessMap(const Image& _img) const;

  /// \brief Convert an assimp mesh into a gz::common::SubMesh
  /// \param[in] _assimpMesh the assimp mesh to load
  /// \param[in] _transform the node transform for the mesh
  /// \return the converted common::Submesh
  public: SubMesh CreateSubMesh(const aiMesh* _assimpMesh,
                                const math::Matrix4d& _transform) const;

  /// \brief Recursively create submeshes scene starting from the root node
  /// \param[in] _scene the assimp scene
  /// \param[in] _node the node being processed
  /// \param[in] _transform the transform of the node being processed
  /// \param[out] _mesh the common::Mesh to edit
  public: void RecursiveCreate(const aiScene* _scene,
                               const aiNode* _node,
                               const math::Matrix4d& _transform,
                               Mesh* _mesh) const;

  /// \brief Recursively create the skeleton starting from the root node
  /// \param[in] _node the node being processed
  /// \param[in] _parent the parent skeleton node
  /// \param[in] _transform the transform of the current node
  /// \param[in] _boneNames set of bone names, used to skip nodes without a bone
  public: void RecursiveSkeletonCreate(
          const aiNode* _node,
          SkeletonNode* _parent,
          const math::Matrix4d& _transform,
          const std::unordered_set<std::string> &_boneNames) const;

  /// \brief Recursively store the bone names starting from the root node
  /// to make sure that only nodes that map to a bone are added to the skeleton
  /// \param[in] _scene the assimp scene
  /// \param[in] _node the node being processed
  /// \param[out] _boneNames set of bone names populated while recursing
  public: void RecursiveStoreBoneNames(
          const aiScene *_scene,
          const aiNode* _node,
          std::unordered_set<std::string>& _boneNames) const;

  /// \brief Apply the the inv bind transform to the skeleton pose.
  /// \remarks have to set the model transforms starting from the root in
  /// breadth first order. Because setting the model transform also updates
  /// the transform based on the parent's inv model transform. Setting the
  /// child before the parent results in the child's transform being
  /// calculated from the "old" parent model transform.
  /// \param[in] _skeleton the skeleton to work on
  public: void ApplyInvBindTransform(SkeletonPtr _skeleton) const;

  /// Get the updated root node transform. The function updates the original
  /// transform by setting the rotation to identity if requested.
  /// \param[in] _scene Scene with axes info stored in meta data
  /// \param[in] _useIdentityRotation Whether to set rotation to identity.
  /// Note: This is currently set to false for glTF / glb meshes.
  /// \return Updated transform
  public: aiMatrix4x4 UpdatedRootNodeTransform(const aiScene *_scene,
      bool _useIdentityRotation = true);

  /// \brief Helper to generate a globally unique key for a texture
  /// \param[in] _texturePath path string from assimp
  /// \return the unique key
  public: std::string FullTextureKey(const std::string &_texturePath) const;

  /// \brief Find the lowest common ancestor (LCA) node for a given set of bones
  /// \param[in] _node the root node to start searching from
  /// \param[in] _boneNames set of bone names to find the LCA for
  /// \return the lowest common ancestor aiNode
  public: const aiNode* FindLowestCommonAncestor(
    const aiNode* _node,
    const std::unordered_set<std::string>& _boneNames) const;

  /// \brief Utility function to check if node name was default
  /// assigned by assimp. Returns false if not a COLLADA file.
  /// \param[in] _name the name of the node to check
  /// \param[in] _extension the mesh file extension
  /// \return whether the node name was default assigned by assimp
  public: bool IsDefaultNodeName(
    const std::string &_name, const std::string &_extension) const;

  /// \brief Utility function to get the node ID of an assimp aiNode.
  /// Returns node name if not a COLLADA file.
  /// \param[in] _node the node being processed
  /// \param[in] _extension the mesh file extension
  /// \return the node ID
  public: std::string GetNodeID(
    const aiNode* _node, const std::string &_extension) const;

  /// \brief Utility function to get the skeleton node name of an assimp aiNode.
  /// Returns node name if not a COLLADA file.
  /// \param[in] _node the node being processed
  /// \param[in] _extension the mesh file extension
  /// \return the skeleton node name
  /// \note This function is intended specifically for skeleton nodes and
  /// animation channels. It replicates ColladaLoader's behavior by prioritizing
  /// the `sid` field over the node `name` or `id` in COLLADA files.
  public: std::string GetSkeletonNodeName(
    const aiNode* _node, const std::string &_extension) const;

  /// \brief Utility function to get the current file extension of the mesh file
  /// \return the file extension
  public: std::string GetFileExtension() const;

  /// \brief Convert aiPrimitiveType to a SubMesh::PrimitiveType. Defaults to
  /// SubMesh::PrimitiveType::Triangles
  /// \param[in] _meshPrimitive the Assimp primitive type to convert
  /// \return the submesh primitive type
  public: SubMesh::PrimitiveType GetSubMeshPrimitiveType(
    const unsigned int _meshPrimitive) const;
};

//////////////////////////////////////////////////
// Utility function to convert to std::string from aiString
static std::string ToString(const aiString& str)
{
  return std::string(str.C_Str());
}

//////////////////////////////////////////////////
bool AssimpLoader::Implementation::IsDefaultNodeName(
    const std::string &_name, const std::string &_extension) const
{
  if (_extension == "dae")
  {
    return _name.find("$ColladaAutoName$") == 0;
  }
  return false;
}

//////////////////////////////////////////////////
SubMesh::PrimitiveType AssimpLoader::Implementation::GetSubMeshPrimitiveType(
    const unsigned int _meshPrimitive) const
{
  switch (_meshPrimitive) {
    case aiPrimitiveType_POINT:
      return SubMesh::PrimitiveType::POINTS;
    case aiPrimitiveType_LINE:
      return SubMesh::PrimitiveType::LINES;
    case aiPrimitiveType_TRIANGLE:
      return SubMesh::PrimitiveType::TRIANGLES;
    default:
      return SubMesh::PrimitiveType::TRIANGLES;
  }
}

//////////////////////////////////////////////////
std::string AssimpLoader::Implementation::GetNodeID(
    const aiNode* _node, const std::string &_extension) const
{
  if (!_node)
    return "";

  if (_extension == "dae" && _node->mMetaData)
  {
    aiString colladaId;
    if (_node->mMetaData->Get(AI_METADATA_COLLADA_ID, colladaId))
    {
      return ToString(colladaId);
    }
  }
  return ToString(_node->mName);
}

//////////////////////////////////////////////////
std::string AssimpLoader::Implementation::GetSkeletonNodeName(
    const aiNode* _node, const std::string &_extension) const
{
  if (!_node)
    return "";

  const std::string nodeName = ToString(_node->mName);
  if (_extension == "dae")
  {
    // ColladaLoader prioritizes `sid` field for skeleton node name,
    // then `name`, then `id`. Make AssimpLoader match this behaviour
    aiString colladaSid;
    if (_node->mMetaData &&
      _node->mMetaData->Get(AI_METADATA_COLLADA_SID, colladaSid))
    {
      return ToString(colladaSid);
    }
    if (!this->IsDefaultNodeName(nodeName, _extension))
    {
      return nodeName;
    }
    return this->GetNodeID(_node, _extension);
  }
  return nodeName;
}

//////////////////////////////////////////////////
std::string AssimpLoader::Implementation::GetFileExtension() const
{
  const auto& filename = this->currentMeshPath;
  std::string extension;
  const std::size_t extIdx = filename.rfind(".");
  if (extIdx != std::string::npos)
  {
    extension = filename.substr(extIdx + 1, filename.size());
  }
  std::transform(extension.begin(), extension.end(),
      extension.begin(), ::tolower);
  return extension;
}

//////////////////////////////////////////////////
std::string AssimpLoader::Implementation::FullTextureKey(
    const std::string &_texturePath) const
{
  if (_texturePath.empty())
    return "";

  // Assimp uses '*' as a prefix for embedded texture paths
  // See https://github.com/assimp/assimp/blob/3e672ff856b0bad35f478cc11acdd903674066ee/include/assimp/texture.h#L66-L81
  if (_texturePath[0] == '*')
  {
    return this->currentMeshPath + "#" + _texturePath;
  }

  if (common::isRelativePath(_texturePath))
  {
    return common::joinPaths(common::parentPath(this->currentMeshPath),
                             _texturePath);
  }

  return _texturePath;
}

const aiNode* AssimpLoader::Implementation::FindLowestCommonAncestor(
    const aiNode* _node, const std::unordered_set<std::string>& _boneNames
) const
{
  if (!_node)
    return nullptr;

  const std::string extension = this->GetFileExtension();
  if (_boneNames.find(this->GetSkeletonNodeName(_node, extension)) !=
      _boneNames.end())
    return _node;

  const aiNode* lca = nullptr;
  for (unsigned i = 0; i < _node->mNumChildren; ++i)
  {
    const aiNode* childLca = FindLowestCommonAncestor(
      _node->mChildren[i], _boneNames);
    if (childLca)
    {
      // If childLCA is the first one found, set it as the root LCA first
      if (!lca)
      {
        lca = childLca;
      }
      // If bones are found in more than one child subtree,
      // this parent node is their LCA
      else
      {
        lca = _node;
        break;
      }
    }
  }
  return lca;
}

//////////////////////////////////////////////////
math::Color AssimpLoader::Implementation::ConvertColor(aiColor4D& _color) const
{
  math::Color col(_color.r, _color.g, _color.b, _color.a);
  return col;
}

//////////////////////////////////////////////////
math::Matrix4d AssimpLoader::Implementation::ConvertTransform(
    const aiMatrix4x4& _sm) const
{
  return math::Matrix4d(
      _sm.a1, _sm.a2, _sm.a3, _sm.a4,
      _sm.b1, _sm.b2, _sm.b3, _sm.b4,
      _sm.c1, _sm.c2, _sm.c3, _sm.c4,
      _sm.d1, _sm.d2, _sm.d3, _sm.d4);
}

//////////////////////////////////////////////////
void AssimpLoader::Implementation::RecursiveCreate(const aiScene* _scene,
    const aiNode* _node, const math::Matrix4d& _transform, Mesh* _mesh) const
{
  if (!_node)
    return;
   // Iterate over children
  for (unsigned childIdx = 0; childIdx < _node->mNumChildren; ++childIdx)
  {
    // Calculate the transform
    auto& child_node = _node->mChildren[childIdx];
    auto nodeTrans = this->ConvertTransform(child_node->mTransformation);
    nodeTrans = _transform * nodeTrans;

    // Finally recursive call to explore subnode
    this->RecursiveCreate(_scene, child_node, nodeTrans, _mesh);
  }
  const std::string extension = this->GetFileExtension();
  // Visit this node, add the submesh
  for (unsigned meshIdx = 0; meshIdx < _node->mNumMeshes; ++meshIdx)
  {
    auto assimpMeshIdx = _node->mMeshes[meshIdx];
    auto& assimpMesh = _scene->mMeshes[assimpMeshIdx];
    auto nodeName = ToString(_node->mName);

    // if node had no name originally and was assigned a default by
    // assimp, replace it with the name of first ancestor node that has a name
    if (this->IsDefaultNodeName(nodeName, extension))
    {
      const aiNode *parent = _node->mParent;
      nodeName = "";
      while (parent && parent != _scene->mRootNode)
      {
        std::string parentName = ToString(parent->mName);
        if (!this->IsDefaultNodeName(parentName, extension))
        {
          nodeName = parentName;
          break;
        }
        parent = parent->mParent;
      }
      if (nodeName.empty())
      {
        static int nodeCounter = 0;
        nodeName = "unnamed_submesh_" + std::to_string(nodeCounter++);
      }
    }
    auto subMesh = this->CreateSubMesh(assimpMesh, _transform);
    subMesh.SetName(nodeName);
    // Now add the bones to the skeleton
    if (assimpMesh->HasBones() && _scene->HasAnimations())
    {
      // TODO(luca) merging skeletons here
      auto skeleton = _mesh->MeshSkeleton();
      if (skeleton)
      {
        // TODO(luca) Append to existing skeleton if multiple submeshes?
        skeleton->SetNumVertAttached(subMesh.VertexCount());
        // Now add the bone weights
        for (unsigned boneIdx = 0; boneIdx < assimpMesh->mNumBones; ++boneIdx)
        {
          auto& bone = assimpMesh->mBones[boneIdx];
          std::string boneNodeName;
          if (const auto node = bone->mNode)
          {
            boneNodeName = this->GetSkeletonNodeName(node, extension);
          }
          else
          {
            boneNodeName = ToString(bone->mName);
          }
          // Apply inverse bind transform to the matching node
          SkeletonNode *skelNode =
              skeleton->NodeByName(boneNodeName);
          if (skelNode == nullptr)
            continue;
          skelNode->SetInverseBindTransform(
              this->ConvertTransform(
                  bone->mOffsetMatrix) * _transform.Inverse());
          for (unsigned weightIdx = 0; weightIdx < bone->mNumWeights;
              ++weightIdx)
          {
            auto vertexWeight = bone->mWeights[weightIdx];
            skeleton->AddVertNodeWeight(
                vertexWeight.mVertexId, boneNodeName, vertexWeight.mWeight);
          }
        }
        // Add node assignment to mesh
        for (unsigned vertexIdx = 0; vertexIdx < subMesh.VertexCount();
            ++vertexIdx)
        {
          for (unsigned i = 0; i < skeleton->VertNodeWeightCount(vertexIdx);
              ++i)
          {
            std::pair<std::string, double> nodeWeight =
              skeleton->VertNodeWeight(vertexIdx, i);
            SkeletonNode *node =
                skeleton->NodeByName(nodeWeight.first);
            subMesh.AddNodeAssignment(vertexIdx,
                            node->Handle(), nodeWeight.second);
          }
        }
      }
    }
    _mesh->AddSubMesh(std::move(subMesh));
  }
}

void AssimpLoader::Implementation::RecursiveStoreBoneNames(
    const aiScene *_scene, const aiNode *_node,
    std::unordered_set<std::string>& _boneNames) const
{
  if (!_node)
    return;

  const std::string extension = this->GetFileExtension();
  for (unsigned meshIdx = 0; meshIdx < _node->mNumMeshes; ++meshIdx)
  {
    auto assimpMeshIdx = _node->mMeshes[meshIdx];
    auto assimpMesh = _scene->mMeshes[assimpMeshIdx];
    for (unsigned boneIdx = 0; boneIdx < assimpMesh->mNumBones; ++boneIdx)
    {
      auto bone = assimpMesh->mBones[boneIdx];
      if (const auto node = bone->mNode)
      {
        _boneNames.insert(this->GetSkeletonNodeName(node, extension));
      }
      else
      {
        _boneNames.insert(ToString(bone->mName));
      }
    }
  }

  // Iterate over children
  for (unsigned childIdx = 0; childIdx < _node->mNumChildren; ++childIdx)
  {
    auto child_node = _node->mChildren[childIdx];
    // Finally recursive call to explore subnode
    this->RecursiveStoreBoneNames(_scene, child_node, _boneNames);
  }
}

//////////////////////////////////////////////////
void AssimpLoader::Implementation::RecursiveSkeletonCreate(const aiNode* _node,
    SkeletonNode* _parent, const math::Matrix4d& _transform,
    const std::unordered_set<std::string> &_boneNames) const
{
  if (_node == nullptr || _parent == nullptr)
    return;

  // First explore this node
  const std::string extension = this->GetFileExtension();
  const auto nodeName = this->GetSkeletonNodeName(_node, extension);
  const auto nodeID = this->GetNodeID(_node, extension);
  auto boneExist = _boneNames.find(nodeName) != _boneNames.end();
  auto nodeTrans = this->ConvertTransform(_node->mTransformation);
  auto skelNode = _parent;

  if (boneExist)
  {
    skelNode = new SkeletonNode(
        _parent, nodeName, nodeID, SkeletonNode::JOINT);
    skelNode->SetTransform(nodeTrans);
  }

  nodeTrans = _transform * nodeTrans;

  for (unsigned childIdx = 0; childIdx < _node->mNumChildren; ++childIdx)
  {
    this->RecursiveSkeletonCreate(
        _node->mChildren[childIdx], skelNode, nodeTrans, _boneNames);
  }
}

//////////////////////////////////////////////////
/// \brief Extract the 8-bit occlusion channel from a decoded texture.
static ImagePtr ExtractOcclusion(const Image &_image)
{
  const auto data = _image.ChannelData(Image::Channel::RED);
  if (data.empty())
  {
    gzerr << "Unable to extract channel data for lightmap\n";
    return nullptr;
  }

  auto result = std::make_shared<Image>();
  result->SetFromData(data.data(), _image.Width(), _image.Height(),
      Image::L_INT8);
  return result;
}

//////////////////////////////////////////////////
AssimpLoader::Implementation::TextureUses
AssimpLoader::Implementation::CollectTextureUses(const aiScene *_scene)
{
  // Assimp exposes a packed texture under different types across versions.
  // Use the same slot as CreateMaterial and ignore its two channel aliases.
  TextureUses uses;
  const aiString fileKey(_AI_MATKEY_TEXTURE_BASE);
  constexpr auto packed = std::pair{
      AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_METALLICROUGHNESS_TEXTURE};
  for (unsigned int i = 0; i < _scene->mNumMaterials; ++i)
  {
    const auto *mat = _scene->mMaterials[i];
    for (unsigned int j = 0; j < mat->mNumProperties; ++j)
    {
      const auto &prop = *mat->mProperties[j];
      if (prop.mKey != fileKey || prop.mIndex != 0)
        continue;
      const auto type = static_cast<aiTextureType>(prop.mSemantic);
      if ((type == aiTextureType_METALNESS ||
          type == aiTextureType_DIFFUSE_ROUGHNESS) &&
          mat->GetTextureCount(packed.first) > 0)
        continue;

      aiString path;
      unsigned int uv = 0;
      auto *uvSet = type == aiTextureType_LIGHTMAP ? &uv : nullptr;
      if (mat->GetTexture(type, 0, &path, nullptr, uvSet) != AI_SUCCESS ||
          !_scene->GetEmbeddedTexture(path.C_Str()))
        continue;

      // An image used as a UV0 lightmap may also supply a color texture
      // or a UV1 lightmap on a different material.
      auto &use = uses[ToString(path)];
      if (type == packed.first)
        use.metallicRoughness = true;
      else if (type != aiTextureType_LIGHTMAP || uv != 0)
        use.needsFullImage = true;
    }
  }
  return uses;
}

//////////////////////////////////////////////////
MaterialPtr AssimpLoader::Implementation::CreateMaterial(
    const aiScene *_scene, unsigned _matIdx, const std::string &_path,
    TextureUses *_uses) const
{
  MaterialPtr mat = std::make_shared<Material>();
  aiColor4D color;
  bool specularDefine = false;
  auto& assimpMat = _scene->mMaterials[_matIdx];
  auto ret = assimpMat->Get(AI_MATKEY_COLOR_DIFFUSE, color);
  if (ret == AI_SUCCESS)
  {
    mat->SetDiffuse(this->ConvertColor(color));
  }
  ret = assimpMat->Get(AI_MATKEY_COLOR_AMBIENT, color);
  if (ret == AI_SUCCESS)
  {
    specularDefine = true;
    mat->SetAmbient(this->ConvertColor(color));
  }
  ret = assimpMat->Get(AI_MATKEY_COLOR_SPECULAR, color);
  if (ret == AI_SUCCESS)
  {
    mat->SetSpecular(this->ConvertColor(color));
  }
  ret = assimpMat->Get(AI_MATKEY_COLOR_EMISSIVE, color);
  if (ret == AI_SUCCESS)
  {
    mat->SetEmissive(this->ConvertColor(color));
  }
  float shininess;
  ret = assimpMat->Get(AI_MATKEY_SHININESS, shininess);
  if (ret == AI_SUCCESS)
  {
    mat->SetShininess(shininess);
  }
  float opacity = 1.0;
  ret = assimpMat->Get(AI_MATKEY_OPACITY, opacity);
  if (ret == AI_SUCCESS)
  {
    mat->SetTransparency(1.0 - opacity);
    mat->SetBlendFactors(opacity, 1.0 - opacity);
  }

  // basic support for transmission - currently just overrides opacity
  // \todo(iche033) The transmission factor can be used with volume
  // material extension to simulate effects like refraction
  // so consider also extending support for other properties like
  // AI_MATKEY_VOLUME_THICKNESS_FACTOR
  float transmission = 0.0;
  ret = assimpMat->Get(AI_MATKEY_TRANSMISSION_FACTOR, transmission);
  if (ret == AI_SUCCESS)
  {
    mat->SetTransparency(transmission);
  }

  // TODO(luca) more than one texture, Gazebo assumes UV index 0
  Pbr pbr;
  aiString texturePath(_path.c_str());
  ret = assimpMat->GetTexture(aiTextureType_DIFFUSE, 0, &texturePath);
  // TODO(luca) check other arguments,
  // type of mappings to be UV, uv index, blend mode
  if (ret == AI_SUCCESS)
  {
    std::string textureKey = this->FullTextureKey(texturePath.C_Str());

    auto [texName, texData] = this->LoadTexture(
        _scene, texturePath, this->GenerateTextureName(textureKey, "Diffuse"),
        true, false);
    // If texture is not embedded, just set the texture
    // image to the path to the parent folder of the texture.
    if (texData)
      mat->SetTextureImage(texName, texData);
    else
      mat->SetTextureImage(texName, _path);

    // Now set the alpha from texture, if enabled, only supported in GLTF
    aiString alphaMode;
    auto paramRet = assimpMat->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode);
    if (paramRet == AI_SUCCESS)
    {
      // Only enable if it's set to MASK, BLEND not supported yet
      if (strcmp(alphaMode.C_Str(), "MASK") == 0)
      {
        double alphaCutoff = mat->AlphaThreshold();
        bool twoSided = mat->TwoSidedEnabled();
        // Ignore return value, parameter unchanged if value is not set
        assimpMat->Get(AI_MATKEY_GLTF_ALPHACUTOFF, alphaCutoff);
        assimpMat->Get(AI_MATKEY_TWOSIDED, twoSided);
        mat->SetAlphaFromTexture(true, alphaCutoff, twoSided);
      }
    }
  }

  // Check whether this material needs the same image for its lightmap.
  aiString lightmapPath;
  unsigned int uvIdx = 0;
  const bool hasLightmap = assimpMat->GetTexture(aiTextureType_LIGHTMAP,
      0, &lightmapPath, nullptr, &uvIdx) == AI_SUCCESS;
  const bool embeddedLightmap = _uses && hasLightmap &&
      _scene->GetEmbeddedTexture(lightmapPath.C_Str());

  // Edge case for GLTF, Metal and Rough texture are embedded in a
  // MetallicRoughness texture with metalness in B and roughness in G
  // Open, preprocess and split into metal and roughness map
  ret = assimpMat->GetTexture(
      AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_METALLICROUGHNESS_TEXTURE,
      &texturePath);
  if (ret == AI_SUCCESS)
  {
    std::string textureKey = this->FullTextureKey(texturePath.C_Str());
    auto it = this->splitMapCache.find(textureKey);
    if (it != this->splitMapCache.end())
    {
      gzdbg << "Split PBR maps for [" << textureKey << "] found in cache"
            << std::endl;
      pbr.SetMetalnessMap(this->GenerateTextureName(textureKey, "Metalness"),
                          it->second.first);
      pbr.SetRoughnessMap(this->GenerateTextureName(textureKey, "Roughness"),
                          it->second.second);
    }
    else
    {
      // Reuse this decode for the lightmap below. Leave unrelated
      // sources uncached once their two channels have been split.
      const bool shared = embeddedLightmap && texturePath == lightmapPath;
      auto [texName, texData] = this->LoadTexture(
          _scene, texturePath,
          this->GenerateTextureName(textureKey, "MetallicRoughness"), shared);

      if (texData == nullptr)
      {
        gzerr << "Unable to load MetallicRoughness texture [" << textureKey
              << "]" << std::endl;
      }
      else
      {
        gzdbg << "Splitting MetallicRoughness map for [" << textureKey << "]"
              << std::endl;
        auto splitMaps = this->SplitMetallicRoughnessMap(*texData);
        if (splitMaps.first)
        {
          pbr.SetMetalnessMap(
              this->GenerateTextureName(textureKey, "Metalness"),
              splitMaps.first);
        }
        if (splitMaps.second)
        {
          pbr.SetRoughnessMap(
              this->GenerateTextureName(textureKey, "Roughness"),
              splitMaps.second);
        }
        this->splitMapCache[textureKey] = splitMaps;
      }
    }
  }
  else
  {
    // Load the textures separately
    ret = assimpMat->GetTexture(aiTextureType_METALNESS, 0, &texturePath);
    if (ret == AI_SUCCESS)
    {
      std::string textureKey = this->FullTextureKey(texturePath.C_Str());
      auto [texName, texData] =
      this->LoadTexture(_scene, texturePath,
                        this->GenerateTextureName(textureKey, "Metalness"),
                        true, false);
      pbr.SetMetalnessMap(textureKey, texData);
    }
    ret = assimpMat->GetTexture(
        aiTextureType_DIFFUSE_ROUGHNESS, 0, &texturePath);
    if (ret == AI_SUCCESS)
    {
      std::string textureKey = this->FullTextureKey(texturePath.C_Str());
      auto [texName, texData] =
          this->LoadTexture(_scene, texturePath,
                            this->GenerateTextureName(textureKey, "Roughness"),
                            true, false);
      pbr.SetRoughnessMap(textureKey, texData);
    }
  }

  // Only UV0 uses the red channel. Other UV sets need the original image.
  if (hasLightmap)
  {
    const auto key = this->FullTextureKey(lightmapPath.C_Str());
    const auto name = this->GenerateTextureName(key, "Lightmap");
    TextureUse *use = nullptr;
    if (uvIdx == 0 && embeddedLightmap)
    {
      // Only inspect the other materials when a red channel is requested.
      if (_uses->empty())
        *_uses = CollectTextureUses(_scene);
      use = &(*_uses)[ToString(lightmapPath)];
      const auto cached = this->imageCache.find(key);
      if (cached != this->imageCache.end() && cached->second.occlusionOnly)
        use->red = cached->second.data;
    }
    if (use && use->red)
    {
      pbr.SetLightMap(name, uvIdx, use->red);
    }
    else
    {
      auto [texName, texData] = this->LoadTexture(_scene, lightmapPath, name);
      if (uvIdx > 0)
        pbr.SetLightMap(texName, uvIdx, texData);
      else if (!texData)
        gzerr << "Unable to load lightmap [" << key << "]" << std::endl;
      else if (auto red = ExtractOcclusion(*texData))
      {
        pbr.SetLightMap(texName, uvIdx, red);
        if (use)
        {
          // Replace the source only after any metallic-roughness split
          // and only if no other material needs it in full color.
          use->red = red;
          if (!use->needsFullImage &&
              (!use->metallicRoughness || this->splitMapCache.count(key)))
            this->imageCache[key] = {red, true};
        }
      }
    }
  }

  // Assimp OBJ exporter treats height and normal maps the same way
  if (assimpMat->GetTexture(
          aiTextureType_NORMALS, 0, &texturePath) == AI_SUCCESS ||
      assimpMat->GetTexture(
          aiTextureType_HEIGHT, 0, &texturePath) == AI_SUCCESS)
  {
    std::string textureKey = this->FullTextureKey(texturePath.C_Str());
    auto [texName, texData] = this->LoadTexture(
      _scene, texturePath, this->GenerateTextureName(textureKey, "Normal"),
      true, false);
    // TODO(luca) different normal map spaces
    pbr.SetNormalMap(textureKey, NormalMapSpace::TANGENT, texData);
  }
  ret = assimpMat->GetTexture(aiTextureType_EMISSIVE, 0, &texturePath);
  if (ret == AI_SUCCESS)
  {
    std::string textureKey = this->FullTextureKey(texturePath.C_Str());
    auto [texName, texData] = this->LoadTexture(
      _scene, texturePath, this->GenerateTextureName(textureKey, "Emissive"),
      true, false);
    pbr.SetEmissiveMap(textureKey, texData);
  }

  ret = assimpMat->GetTexture(aiTextureType_SPECULAR, 0, &texturePath);
  if (ret == AI_SUCCESS)
  {
    std::string textureKey = this->FullTextureKey(texturePath.C_Str());
    auto [texName, texData] = this->LoadTexture(
      _scene, texturePath, this->GenerateTextureName(textureKey, "Specular"),
      true, false);
    pbr.SetSpecularMap(textureKey);
  }

  float value;
  ret = assimpMat->Get(AI_MATKEY_METALLIC_FACTOR, value);
  if (ret == AI_SUCCESS)
  {
    if (!specularDefine)
    {
      mat->SetSpecular(math::Color(value, value, value));
    }
    pbr.SetMetalness(value);
  }
  ret = assimpMat->Get(AI_MATKEY_ROUGHNESS_FACTOR, value);
  if (ret == AI_SUCCESS)
  {
    pbr.SetRoughness(value);
  }
  mat->SetPbrMaterial(pbr);
  return mat;
}

//////////////////////////////////////////////////
std::pair<std::string, ImagePtr> AssimpLoader::Implementation::LoadTexture(
    const aiScene* _scene,
    const aiString& _texturePath,
    const std::string& _textureName,
    bool _shouldCache,
    bool _loadFullTexture) const
{
  std::pair<std::string, ImagePtr> ret;
  std::string textureKey = this->FullTextureKey(_texturePath.C_Str());
  // Check if the texture is embedded or not
  auto embeddedTexture = _scene->GetEmbeddedTexture(_texturePath.C_Str());

  // A cached red channel cannot satisfy a request for the full image.
  auto it = this->imageCache.find(textureKey);
  if (it != this->imageCache.end() && !it->second.occlusionOnly)
  {
    gzdbg << "Texture [" << textureKey << "] found in cache" << std::endl;
    if (embeddedTexture)
    {
      ret.first = _textureName;
    }
    else
    {
      ret.first = ToString(_texturePath);
    }
    ret.second = it->second.data;
    return ret;
  }

  if (embeddedTexture)
  {
    // Load embedded texture
    ret.first = _textureName;
    gzdbg << "Loading embedded texture [" << textureKey << "] as ["
          << _textureName << "]" << std::endl;
    ret.second = this->LoadEmbeddedTexture(embeddedTexture);
    if (_shouldCache)
    {
      this->imageCache[textureKey] = {ret.second};
    }
  }
  else
  {
    ret.first = ToString(_texturePath);
    if (_loadFullTexture)
    {
      // Load external texture from disk
      if (common::exists(textureKey))
      {
        gzdbg << "Loading external texture [" << textureKey << "]" << std::endl;
        // Textures are uploaded to the GPU as RGBA; decode straight to RGBA in
        // a single pass to avoid a later channel conversion.
        ret.second = std::make_shared<Image>();
        ret.second->Load(textureKey, Image::PixelFormatType::RGBA_INT8);
        if (_shouldCache)
        {
          this->imageCache[textureKey] = {ret.second};
        }
      }
      else
      {
        gzerr << "External texture [" << textureKey << "] not found"
              << std::endl;
      }
    }
  }
  return ret;
}

std::pair<ImagePtr, ImagePtr>
    AssimpLoader::Implementation::SplitMetallicRoughnessMap(
    const Image &_img) const
{
  std::pair<ImagePtr, ImagePtr> ret;
  // Metalness in B roughness in G
  const auto width = _img.Width();
  const auto height = _img.Height();

  std::vector<unsigned char> metalnessData8bit =
      _img.ChannelData(Image::Channel::BLUE);
  std::vector<unsigned char> roughnessData8bit =
      _img.ChannelData(Image::Channel::GREEN);

  if (metalnessData8bit.empty() || roughnessData8bit.empty())
  {
    gzerr << "Unable to extract channel data when splitting metallic "
          << "roughness map: " << std::endl;
    return ret;
  }

  // First is metal, second is rough
  ret.first = std::make_shared<Image>();
  ret.first->SetFromData(&metalnessData8bit[0], width, height, Image::L_INT8);
  ret.second = std::make_shared<Image>();
  ret.second->SetFromData(&roughnessData8bit[0], width, height, Image::L_INT8);
  return ret;
}

//////////////////////////////////////////////////
ImagePtr AssimpLoader::Implementation::LoadEmbeddedTexture(
    const aiTexture* _texture) const
{
  if (_texture->mHeight == 0)
  {
    Image::PixelFormatType format =
        Image::PixelFormatType::UNKNOWN_PIXEL_FORMAT;
    if (_texture->CheckFormat("png"))
    {
      format = Image::PixelFormatType::COMPRESSED_PNG;
    }
    else if (_texture->CheckFormat("jpg"))
    {
      format = Image::PixelFormatType::COMPRESSED_JPEG;
    }
    if (format != Image::PixelFormatType::UNKNOWN_PIXEL_FORMAT)
    {
      auto img = std::make_shared<Image>();
      // Textures are uploaded to the GPU as RGBA; decode straight to RGBA in a
      // single pass to avoid a later channel conversion.
      img->SetFromCompressedData(
          reinterpret_cast<unsigned char *>(_texture->pcData),
          _texture->mWidth, format, Image::PixelFormatType::RGBA_INT8);
      return img;
    }
    else
    {
      gzerr << "Unable to load embedded texture. "
            << "Unsupported compressed image format"
            << std::endl;
    }
  }
  return ImagePtr();
}

//////////////////////////////////////////////////
std::string AssimpLoader::Implementation::GenerateTextureName(
    const std::string &_texId, const std::string &_type) const
{
  return _texId + "_" + _type;
}

//////////////////////////////////////////////////
SubMesh AssimpLoader::Implementation::CreateSubMesh(
    const aiMesh* _assimpMesh, const math::Matrix4d& _transform) const
{
  SubMesh subMesh;
  math::Matrix4d rot = _transform;
  rot.SetTranslation(math::Vector3d::Zero);
  // Now create the submesh
  subMesh.SetPrimitiveType(
      this->GetSubMeshPrimitiveType(_assimpMesh->mPrimitiveTypes));
  for (unsigned vertexIdx = 0; vertexIdx < _assimpMesh->mNumVertices;
      ++vertexIdx)
  {
    // Add the vertex
    math::Vector3d vertex;
    vertex.X(_assimpMesh->mVertices[vertexIdx].x);
    vertex.Y(_assimpMesh->mVertices[vertexIdx].y);
    vertex.Z(_assimpMesh->mVertices[vertexIdx].z);
    vertex = _transform * vertex;
    subMesh.AddVertex(vertex);
    if (_assimpMesh->HasNormals()) {
      math::Vector3d normal;
      normal.X(_assimpMesh->mNormals[vertexIdx].x);
      normal.Y(_assimpMesh->mNormals[vertexIdx].y);
      normal.Z(_assimpMesh->mNormals[vertexIdx].z);
      normal = rot * normal;
      normal.Normalize();
      subMesh.AddNormal(normal);
    }
    // Iterate over sets of texture coordinates
    for (unsigned int i = 0; i < AI_MAX_NUMBER_OF_TEXTURECOORDS; ++i)
    {
      if (!_assimpMesh->HasTextureCoords(i))
        continue;
      math::Vector3d texcoords;
      texcoords.X(_assimpMesh->mTextureCoords[i][vertexIdx].x);
      texcoords.Y(_assimpMesh->mTextureCoords[i][vertexIdx].y);
      subMesh.AddTexCoordBySet(texcoords.X(), texcoords.Y(), i);
    }
  }
  for (unsigned faceIdx = 0; faceIdx < _assimpMesh->mNumFaces; ++faceIdx)
  {
    auto& face = _assimpMesh->mFaces[faceIdx];
    for (unsigned int i = 0; i < face.mNumIndices; ++i)
    {
      subMesh.AddIndex(face.mIndices[i]);
    }
  }
  subMesh.SetMaterialIndex(_assimpMesh->mMaterialIndex);
  if (subMesh.NormalCount() == 0u){
    subMesh.RecalculateNormals();
  }
  return subMesh;
}

namespace
{
//////////////////////////////////////////////////
/// \brief Convert assimp assertion failures into exceptions instead of
/// aborting the whole process. Assertion enabled assimp builds (such as
/// the Ubuntu packages) call std::abort on internal assertion failures,
/// even for well formed input files, e.g. a COLLADA file with an empty
/// <init_from/> element. The exception is caught in Load and reported as
/// a load failure.
/// \remarks The signature must match assimp's AiAssertHandler function
/// pointer type, so the string parameters cannot be std::string.
/// \param[in] _failedExpression Text of the assertion that failed.
/// \param[in] _file Source file of the assertion, from __FILE__.
/// \param[in] _line Source line of the assertion, from __LINE__.
void ThrowOnAssimpAssert(const char *_failedExpression, const char *_file,
    int _line)
{
  throw std::runtime_error(std::string("assimp assertion failure: ") +
      _failedExpression + " at " + _file + ":" + std::to_string(_line));
}
}  // namespace

//////////////////////////////////////////////////
bool AssimpLoader::Implementation::IsDefaultMaterial(
    const aiMaterial* _assimpMat, const std::string &_extension) const
{
  if (_extension == "stl")
  {
    return true;
  }
  aiString matName;
  if ((_assimpMat->Get(AI_MATKEY_NAME, matName) == AI_SUCCESS) &&
      (ToString(matName) == AI_DEFAULT_MATERIAL_NAME) &&
      (_assimpMat->mNumProperties == 2))
  {
    return true;
  }
  return false;
}

//////////////////////////////////////////////////
AssimpLoader::AssimpLoader()
: MeshLoader(), dataPtr(utils::MakeUniqueImpl<Implementation>())
{
  Assimp::setAiAssertHandler(ThrowOnAssimpAssert);
  this->dataPtr->importer.SetPropertyBool(AI_CONFIG_PP_FD_REMOVE, true);
  this->dataPtr->importer.SetPropertyBool(
      AI_CONFIG_IMPORT_REMOVE_EMPTY_BONES, false);
  this->dataPtr->importer.SetPropertyBool(
    AI_CONFIG_IMPORT_COLLADA_USE_COLLADA_NAMES, true);
}

//////////////////////////////////////////////////
AssimpLoader::~AssimpLoader()
{
}

//////////////////////////////////////////////////
Mesh *AssimpLoader::Load(const std::string &_filename)
{
  this->dataPtr->currentMeshPath = _filename;
  Mesh *mesh = new Mesh();
  std::string path = common::parentPath(_filename);
  const aiScene* scene = nullptr;
  try
  {
    scene = this->dataPtr->importer.ReadFile(_filename,
        aiProcess_JoinIdenticalVertices |
        aiProcess_FindDegenerates |
        aiProcess_RemoveRedundantMaterials |
        aiProcess_SortByPType |
        aiProcess_FlipUVs |
        aiProcess_PopulateArmatureData |
        aiProcess_Triangulate |
        aiProcess_GenNormals |
        0);
  }
  catch (const std::exception &_e)
  {
    gzerr << "Exception while importing mesh [" << _filename << "]: "
          << _e.what() << std::endl;
    scene = nullptr;
  }
  if (scene == nullptr)
  {
    gzerr << "Unable to import mesh [" << _filename << "]" << std::endl;
    return mesh;
  }
  auto& rootNode = scene->mRootNode;
  const std::string extension = this->dataPtr->GetFileExtension();

  // compute assimp root node transform
  const bool isGltf = extension == "glb" || extension == "gltf";
  auto transform = this->dataPtr->UpdatedRootNodeTransform(scene,
    !isGltf);
  auto rootTransform = this->dataPtr->ConvertTransform(transform);

  Implementation::TextureUses uses;
  auto *embeddedUses = isGltf && scene->mNumTextures > 0 ? &uses : nullptr;

  // Add the materials first
  for (unsigned _matIdx = 0; _matIdx < scene->mNumMaterials; ++_matIdx)
  {
    if (this->dataPtr->IsDefaultMaterial(scene->mMaterials[_matIdx], extension))
    {
      continue;
    }
    auto mat = this->dataPtr->CreateMaterial(scene, _matIdx, path,
        embeddedUses);
    // Warn if file is an OBJ file with real PBR information
    common::Pbr defaultPbr;
    if (extension == "obj" && *mat->PbrMaterial() != defaultPbr)
    {
      gzwarn << "OBJ file with PBR materials detected in mesh ["
             << _filename
             << "]. Note that the fields in the .mtl file may not be read as "
             << "expected (eg. if you exported this file with Blender). "
             << "Use GLTF for a more modern format that supports PBR."
             << std::endl;
    }
    mesh->AddMaterial(mat);
  }
  // Create the skeleton
  std::unordered_set<std::string> boneNames;
  this->dataPtr->RecursiveStoreBoneNames(scene, rootNode, boneNames);
  if (!boneNames.empty())
  {
    const aiNode* lcaNode = this->dataPtr->FindLowestCommonAncestor(rootNode,
                                                                    boneNames);
    const aiNode* skelRoot = lcaNode ? lcaNode : rootNode;

    const std::string rootName = this->dataPtr->GetSkeletonNodeName(
        skelRoot, extension);
    const std::string rootID = this->dataPtr->GetNodeID(skelRoot, extension);
    auto rootSkelNode = new SkeletonNode(
        nullptr, rootName, rootID, SkeletonNode::NODE);
    rootSkelNode->SetTransform(rootTransform);
    rootSkelNode->SetModelTransform(rootTransform);
    for (unsigned childIdx = 0; childIdx < skelRoot->mNumChildren; ++childIdx)
    {
      // First populate the skeleton with the node transforms
      this->dataPtr->RecursiveSkeletonCreate(
          skelRoot->mChildren[childIdx], rootSkelNode,
          rootTransform, boneNames);
    }
    rootSkelNode->SetParent(nullptr);

    SkeletonPtr rootSkeleton = std::make_shared<Skeleton>(rootSkelNode);
    mesh->SetSkeleton(rootSkeleton);
  }
  // Now create the meshes
  // Recursive call to keep track of transforms,
  // mesh is passed by reference and edited throughout
  this->dataPtr->RecursiveCreate(scene, rootNode, rootTransform, mesh);
  auto rootSkeleton = mesh->MeshSkeleton();
  // Add the animations
  if (rootSkeleton)
  {
    for (unsigned animIdx = 0; animIdx < scene->mNumAnimations; ++animIdx)
    {
      auto& anim = scene->mAnimations[animIdx];
      auto animName = ToString(anim->mName);
      if (animName.empty())
      {
        animName = "animation" +
                   std::to_string(rootSkeleton->AnimationCount() + 1);
      }
      SkeletonAnimation* skelAnim = new SkeletonAnimation(animName);
      for (unsigned chanIdx = 0; chanIdx < anim->mNumChannels; ++chanIdx)
      {
        auto& animChan = anim->mChannels[chanIdx];
        auto chanName = ToString(animChan->mNodeName);
        if (auto animNode = scene->mRootNode->FindNode(animChan->mNodeName))
        {
          chanName = this->dataPtr->GetSkeletonNodeName(animNode, extension);
        }
        auto numKeys = std::max(
            animChan->mNumPositionKeys, animChan->mNumRotationKeys);
        // Position and rotation arrays might be different lengths,
        // iterate over the maximum of the two, safely access by checking
        // number of keys
        for (unsigned keyIdx = 0; keyIdx < numKeys; ++keyIdx)
        {
          // Note, Scaling keys are not supported right now
          // Compute the position into a math pose
          auto& posKey = animChan->mPositionKeys[
            std::min(keyIdx, animChan->mNumPositionKeys - 1)];
          auto& quatKey = animChan->mRotationKeys[
            std::min(keyIdx, animChan->mNumRotationKeys - 1)];
          math::Vector3d pos(posKey.mValue.x, posKey.mValue.y, posKey.mValue.z);
          math::Quaterniond quat(quatKey.mValue.w, quatKey.mValue.x,
              quatKey.mValue.y, quatKey.mValue.z);
          math::Pose3d pose(pos, quat);
          // Time is in ms
          skelAnim->AddKeyFrame(chanName, posKey.mTime / 1000.0, pose);
        }
      }
      rootSkeleton->AddAnimation(skelAnim);
    }

    this->dataPtr->ApplyInvBindTransform(rootSkeleton);
  }
  else if (scene->mNumAnimations > 0)
  {
    gzwarn << "Mesh [" << _filename
           << "] contains animations but no skeleton was found. "
           << "Animations will not be loaded." << std::endl;
  }

  return mesh;
}

/////////////////////////////////////////////////
void AssimpLoader::Implementation::ApplyInvBindTransform(
    SkeletonPtr _skeleton) const

{
  if (!_skeleton)
    return;

  std::queue<SkeletonNode *> queue;
  queue.push(_skeleton->RootNode());

  while (!queue.empty())
  {
    SkeletonNode *node = queue.front();
    queue.pop();
    if (nullptr == node)
      continue;

    if (node->HasInvBindTransform())
    {
      node->SetModelTransform(node->InverseBindTransform().Inverse(), false);
    }
    for (unsigned int i = 0; i < node->ChildCount(); i++)
      queue.push(node->Child(i));
  }
}

/////////////////////////////////////////////////
aiMatrix4x4 AssimpLoader::Implementation::UpdatedRootNodeTransform(
    const aiScene *_scene, bool _useIdentityRotation)
{
  // Some assets apear to be rotated by 90 degrees as documented here
  // https://github.com/assimp/assimp/issues/849.
  auto transform = _scene->mRootNode->mTransformation;
  if (_useIdentityRotation)
  {
    // drop rotation, but keep scaling and position
    aiVector3D rootScaling, rootAxis, rootPos;
    float angle;
    transform.Decompose(rootScaling, rootAxis, angle, rootPos);
    transform = aiMatrix4x4(rootScaling, aiQuaternion(), rootPos);
  }
  // for glTF / glb meshes, it was found that the transform is needed to
  // produce a result that is consistent with other engines / glTF viewers.
  else
  {
    transform = _scene->mRootNode->mTransformation;
  }
  return transform;
}

}
}
