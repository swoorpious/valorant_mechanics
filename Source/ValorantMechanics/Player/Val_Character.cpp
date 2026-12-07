// Copyright 2025 swaroop. Personal Unreal Engine project inspired by VALORANT.


#include "Val_Character.h"

#include "ValorantMechanics/Anim/Val_PlayerAnimInstance.h"
#include "ValorantMechanics/Weapon/CommonWeapon.h"
#include "ValorantMechanics/ValorantMechanics.h"
#include "ValorantMechanics/Core/Val_DefaultGameMode.h"
#include "ValorantMechanics/Core/Log.h"

#include "PlayerComponents/Val_CharacterMovementComponent.h"
#include "PlayerComponents/Val_PlayerInventory.h"
#include "Controller/Val_PlayerController.h"

#include "Components/CapsuleComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
// #include "Engine/LocalPlayer.h"
#include "SAdvancedRotationInputBox.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ValorantMechanics/Weapon/Val_WeaponAnimConfig.h"


AVal_Character::AVal_Character(const FObjectInitializer& ObjectInitializer) :
Super(ObjectInitializer.SetDefaultSubobjectClass<UVal_CharacterMovementComponent>(CharacterMovementComponentName))
{
    PrimaryActorTick.bCanEverTick = true;

    _inventory = CreateDefaultSubobject<UVal_PlayerInventory>(TEXT("Player Inventory"));
    

    RootComponent = GetCapsuleComponent();
    sceneComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Scene"));
    sceneComponent->SetupAttachment(RootComponent);
    
    characterMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Character Mesh"));
    characterMesh->SetupAttachment(sceneComponent);
    characterMesh->CastShadow = false;
    characterMesh->bCastDynamicShadow = true;
    characterMesh->SetSimulatePhysics(false);
    
    characterMeshCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("Character Mesh Camera"));
    characterMeshCamera->SetupAttachment(characterMesh, socketData.cameraSocket);
    characterMeshCamera->bUsePawnControlRotation = false;

    audioComponent = CreateDefaultSubobject<UAudioComponent>(TEXT("Audio Component"));
    audioComponent->SetupAttachment(RootComponent);
    audioComponent->bAutoActivate = false;
    audioComponent->bAutoRegister = true;
    audioComponent->bIsUISound = true;
    audioComponent->bAllowSpatialization = false;
    

    bUseControllerRotationYaw = false;
    bUseControllerRotationPitch = false;
    bUseControllerRotationRoll = false;

    bReplicates = true;

    // disable physics
    GetMesh()->SetSimulatePhysics(false);
    characterMesh->SetSimulatePhysics(false);
    characterMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    characterMesh->SetCollisionResponseToAllChannels(ECR_Ignore);

    
}


void AVal_Character::Landed(const FHitResult& Hit)
{
    const float fallSpeed = -_charMovementComponent->Velocity.Z;
    Super::Landed(Hit);

    if (fallSpeed >= 2400.f)
        playMoveStateBasedAudioCue(ECharMovementSounds::Bass, .9f, .9f);
    else if (fallSpeed >= 1500.f)
        playMoveStateBasedAudioCue(ECharMovementSounds::Bass, .6f, 1.1f);

    playMoveStateBasedAudioCue(ECharMovementSounds::JumpLand);
}

void AVal_Character::BeginPlay()
{
    Super::BeginPlay();
    
    _charMovementComponent = Cast<UVal_CharacterMovementComponent>(GetCharacterMovement());
    _playerAnimInstance = Cast<UVal_PlayerAnimInstance>(characterMesh->GetAnimInstance());
    if (!_charMovementComponent) LOGObjName(this, Val_Player, Error, "_charMovementComponent is likely a nullptr.");
    if (!_playerAnimInstance) LOGObjName(this, Val_Player, Error, "_playerAnimInstance is likely a nullptr.");

    // must happen BEFORE weapon spawning/auto-equip below - weaponEquip() now
    // reads getLastLookRotator() (via _resetRecoil()) to establish its clean
    // recoil baseline, and would otherwise read the zero-initialized default
    _lastLookRotation = FRotator(
        sceneComponent->GetRelativeRotation().Pitch,
        GetActorRotation().Yaw,
        0.f
        );

    if (const auto* e = GetWorld()->GetAuthGameMode<AVal_DefaultGameMode>())
    {
        if (e->meleeToSpawn)     SpawnWeapon(e->meleeToSpawn,     !e->secondaryToSpawn && !e->primaryToSpawn);
        if (e->secondaryToSpawn) SpawnWeapon(e->secondaryToSpawn, !e->primaryToSpawn);
        if (e->primaryToSpawn)   SpawnWeapon(e->primaryToSpawn,   true);
    }
    
    /*
     * make mesh render always on top
     *
     * this requires the base mesh material to have
     * MF_FOV_and_clip_fix applied to the world position offset node
     */
    UMaterialInterface* const base_mat = characterMesh->GetMaterial(0);
    if (base_mat)
    {
        UMaterialInstanceDynamic* const mid = UMaterialInstanceDynamic::Create(base_mat, this, FName("AVal_Character"));
        characterMesh->SetMaterial(0, mid);
        mid->SetScalarParameterValue(TEXT("Target FOV"), targetFOV);
        mid->SetScalarParameterValue(TEXT("Scale in Depth"), targetRenderScaleInDepth);
        
        LOGObjName(this, Val_Player, Warning, "FOV and clip fix material created at for characterMesh");
        
    } else LOGObjName(this, Val_Player, Warning, "characterMesh has no material at index 0");
}



void AVal_Character::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    _updateMovementStateFromInput();
    _updateFootsteps(DeltaTime);
    _updateCrouchTransition(DeltaTime);
    
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(
            -1,
            DeltaTime,
            FColor::Magenta,
            FString::Printf(
                TEXT("Player Velocity: %s"),
                *_charMovementComponent->GetLastUpdateVelocity().ToString()
            ));
    }
}


void AVal_Character::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    Super::SetupPlayerInputComponent(PlayerInputComponent);
}


void AVal_Character::playMoveStateBasedAudioCue(
        const ECharMovementSounds state,
        const float vol,
        const float p
        ) const
{
    if (!moveSoundCues) return;

    const FCharMovementSoundCue* cue = moveSoundCues->cues.Find(state);
    if (!cue || cue->soundVariations.Num() == 0) return;

    USoundBase* sound = cue->soundVariations[FMath::RandHelper(cue->soundVariations.Num())].Get();
    if (!sound) return;

    const float volume = FMath::Clamp(vol, cue->volumeMin, cue->volumeMax);
    const float pitch  = FMath::Clamp(p, cue->pitchMin, cue->pitchMax);

    UGameplayStatics::PlaySoundAtLocation(this, sound, GetActorLocation(), volume, pitch);
}


void AVal_Character::SpawnWeapon(const TSubclassOf<ACommonWeapon>& weaponToSpawn, bool shouldAutoEquip)
{
    if (!weaponToSpawn) return;

    if (ACommonWeapon* spawned_weapon = GetWorld()->SpawnActor<ACommonWeapon>(weaponToSpawn))
    {
        spawned_weapon->SetOwner(this);
        spawned_weapon->AttachToComponent(characterMesh, FAttachmentTransformRules::SnapToTargetIncludingScale, socketData.rightWeaponMasterSocket);
        spawned_weapon->SetActorHiddenInGame(true); // hidden by default, EquipWeapon(...) will unhide
        spawned_weapon->tryWeaponPickUp(this);

        _inventory->addWeaponToInventory(spawned_weapon);

        if (shouldAutoEquip) this->EquipWeapon(spawned_weapon->getWeaponType(), EEquipType::EquipDefault);
        
    }
    
}


void AVal_Character::EquipWeapon(const EWeaponType weaponType, const EEquipType equipType = EEquipType::EquipDefault)
{
    if (const auto& e = _inventory->getEquippedWeapon())
    {
        // return if trying to switch to the already equipped weapon
        if (e->getWeaponType() == weaponType) return;
        if (_inventory->hasWeapon(weaponType)) UnequipWeapon(e->getWeaponType());
    }
    
    ACommonWeapon* inv_weapon = _inventory->getWeaponByType(weaponType);
    if (!inv_weapon)
    {
        LOGObjName(this, LogTemp, Warning, "EquipWeapon: no weapon of type %d in inventory", static_cast<int32>(weaponType));
        return;
    }
    inv_weapon->weaponEquip(equipType);
    _inventory->switchEquippedWeapon(weaponType);

    // each weapon can define its own regular/alternate movement speed,
    // so refresh MaxWalkSpeed for whichever mode (walk/run) is currently active.
    Walk(_isWalking);
}


void AVal_Character::UnequipWeapon(const EWeaponType weaponType) const
{
    // TODO: equip next level available weapon type
    ACommonWeapon* weapon = _inventory->getWeaponByType(weaponType);
    if (weapon) weapon->weaponUnequip();
}

// void AVal_Character::pickupWeapon(EWeaponType weaponType)
// {
//     
// }


void AVal_Character::DropWeapon(EWeaponType weaponType)
{
    ACommonWeapon* equipped = _inventory->getEquippedWeapon();
    if (!equipped) return;

    if (equipped->getWeaponType() == weaponType)
    {
        // assuming that the player has a melee weapon at all times
        const bool has_primary = _inventory->hasWeapon(EWeaponType::Primary);
        const bool has_secondary = _inventory->hasWeapon(EWeaponType::Secondary);  
        
        switch (weaponType)
        {
            case EWeaponType::Melee:
            case EWeaponType::Empty:
            default:
                // cannot drop weapon of type empty or melee
                return;
            case EWeaponType::Secondary:
                // when secondary is dropped, equip primary if it exists, or equip melee
                this->EquipWeapon(has_primary ? EWeaponType::Primary : EWeaponType::Melee);
                return;
            case EWeaponType::Primary:
                // when primary is dropped, equip secondary if it exists, or equip melee
                this->EquipWeapon(has_secondary ? EWeaponType::Secondary : EWeaponType::Melee);
                return;
        }
    }

    // TODO: change this when implementing weapon drop and physics for weapon 
    ACommonWeapon* weapon_to_drop = _inventory->getWeaponByType(weaponType);
    weapon_to_drop->tryWeaponDrop();
    if (weapon_to_drop) weapon_to_drop->Destroy();
    _inventory->removeWeaponFromInventory(weaponType);
    
}

bool AVal_Character::isHoldingGun()
{
    const ACommonWeapon* weapon = _inventory->getEquippedWeapon();
    if (!weapon) return false;

    const EWeaponType e = weapon->getWeaponType();
    return e != EWeaponType::Melee && e != EWeaponType::Empty;
}


void AVal_Character::AddMovementInput(FVector WorldDirection, float ScaleValue, bool bForce)
{
    Super::AddMovementInput(WorldDirection, ScaleValue, bForce);
}

void AVal_Character::AddLookInput(const FVector2D lookVector)
{
    if (!sceneComponent) return;

    // TODO: implement FOV scaling for ads weapons -> scaleFOV = currentFOV / baseFOV
    // would use scaleFOV instead later
    FVector2D const viewportSize = GetWorld()->GetGameViewport()->Viewport->GetSizeXY();
    float const cameraFOV = characterMeshCamera->FieldOfView;

    double const yaw = _lastLookRotation.Yaw + lookVector.X * (cameraFOV / viewportSize.X);
    double pitch = _lastLookRotation.Pitch + lookVector.Y * (cameraFOV / viewportSize.X);
    pitch = FMath::Clamp(pitch, -89.9f, 89.9f);

    _lastLookRotation = FRotator(pitch, yaw, 0.f);

    FVector2D recoilOffset = FVector2D::ZeroVector;
    if (const ACommonWeapon* weapon = getEquippedWeapon())
        recoilOffset = weapon->getCurrentRecoilVisualOffset();

    SetLookInput(FVector2D(yaw, pitch) + recoilOffset, false);
}

void AVal_Character::SetLookInput(const FVector2D lookVector, bool shouldCacheValue)
{    if (!sceneComponent) return;

    // pCharacter handles yaw
    FRotator const ac = GetActorRotation();
    FRotator const yaw = FRotator(
        ac.Pitch,
        lookVector.X,
        ac.Roll);
    SetActorRotation(yaw); // update yaw (left/right)


    // SceneComponent handles pitch
    FRotator const sc = sceneComponent->GetRelativeRotation();
    FRotator const pitch = FRotator(
        FMath::Clamp(lookVector.Y, -89.999f, 89.999f),
        sc.Yaw,
        sc.Roll);
    sceneComponent->SetRelativeRotation(pitch); // update pitch (up/down)
    
    if (shouldCacheValue)
        _lastLookRotation = FRotator(pitch.Pitch, yaw.Yaw, 0.f);
}

void AVal_Character::Jump()
{
    Super::Jump();
    
    if (_charMovementComponent->Velocity.IsNearlyZero())
        playMoveStateBasedAudioCue(ECharMovementSounds::JumpUp);
}

void AVal_Character::Walk(const bool started)
{
    // walking is the alternate (slow/quiet) movement mode, running is the regular one.
    // each weapon defines its own regular/alternate speed (heavier weapons slow you down).
    _isWalking = started;

    // crouch owns MaxWalkSpeed while crouched - UnCrouch() calls back into Walk()
    // to restore whichever mode was active once it lets go.
    if (bIsCrouched || !_charMovementComponent) return;

    ACommonWeapon* weapon = _inventory->getEquippedWeapon();
    if (!weapon) return;

    _charMovementComponent->MaxWalkSpeed = started ? weapon->getWeaponWalkSpeed() : weapon->getWeaponRunSpeed();
}

void AVal_Character::Crouch(bool bClientSimulation)
{
    if (shouldUseCustomCrouchSolution)
    {
        const float currHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        _startCrouchTransition(crouchedCapsuleHalfHeight);
        Super::Crouch(bClientSimulation);
        GetCapsuleComponent()->SetCapsuleHalfHeight(currHalfHeight, true);
    }
    else
        Super::Crouch(bClientSimulation);

    ACommonWeapon* weapon = _inventory->getEquippedWeapon();
    if (weapon && _charMovementComponent)
        _charMovementComponent->MaxWalkSpeed = weapon->getWeaponWalkSpeed();

}

void AVal_Character::UnCrouch(bool bClientSimulation)
{
    if (shouldUseCustomCrouchSolution)
    {
        const float currHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        _startCrouchTransition(standingCapsuleHalfHeight);
        
        bIsCrouched = false;
        if (_charMovementComponent) _charMovementComponent->bWantsToCrouch = false;
        K2_OnEndCrouch(_crouchFromHeight_ - crouchedCapsuleHalfHeight, 0.f);
        // GetCapsuleComponent()->SetCapsuleHalfHeight(currHalfHeight, true);
    }
    else
        Super::UnCrouch(bClientSimulation);

    if (_charMovementComponent)
    {
        ACommonWeapon* weapon = _inventory->getEquippedWeapon();
        if (weapon)
            _charMovementComponent->MaxWalkSpeed = _isWalking
                ? weapon->getWeaponWalkSpeed()
                : weapon->getWeaponRunSpeed();
    }
    _updateMovementState(_isWalking ? EMovementState::Walk : EMovementState::Run);
}


void AVal_Character::_startCrouchTransition(const float targetHeight)
{
    _crouchFromHeight_ = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    _crouchToHeight_ = targetHeight;
    _crouchAlpha_ = 0.f;
    _isCrouchTransitioning_ = true;
}

void AVal_Character::_updateCrouchTransition(float DeltaTime)
{
    if (!_isCrouchTransitioning_ || !shouldUseCustomCrouchSolution) return;

    _crouchAlpha_ += DeltaTime / FMath::Max(crouchTransitionDuration, 0.01f);
    const float alpha = FMath::Clamp(_crouchAlpha_, 0.f, 1.f);
    const float eased = FMath::InterpEaseOut(0.f, 1.f, alpha, 2.f);

    const float newHalfHeight = FMath::Lerp(_crouchFromHeight_, _crouchToHeight_, eased);
    const float oldHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const float delta = newHalfHeight - oldHalfHeight;

    // when crouching down, the character may float therefore offset it by the delta
    if (_crouchFromHeight_ > _crouchToHeight_ && _charMovementComponent && !_charMovementComponent->IsFalling())
        AddActorWorldOffset(FVector(0.f, 0.f, delta));
    
    GetCapsuleComponent()->SetCapsuleHalfHeight(newHalfHeight, true);


    if (alpha >= 1.f)
        _isCrouchTransitioning_ = false;
}

void AVal_Character::_updateMovementState(EMovementState newState)
{
    if (_movementState == newState) return;
    _movementState = newState;
    _onMovementStateChangedDelegate_.Broadcast(newState);
}

// called every tick
// drives _movementState off of actual input/movement every tick.
// crouching and being airborne take priority over the walk/run/idle states.
void AVal_Character::_updateMovementStateFromInput()
{
    if (bIsCrouched)
    {
        _updateMovementState(EMovementState::Crouched);
        return;
    }

    if (GetCharacterMovement() && GetCharacterMovement()->IsFalling())
    {
        _updateMovementState(GetVelocity().Z >= 0.f ? EMovementState::Jump_Up : EMovementState::Jump_Fall);
        return;
    }

    if (GetLastMovementInputVector().IsNearlyZero())
    {
        _updateMovementState(EMovementState::Idle);
        return;
    }

    _updateMovementState(_isWalking ? EMovementState::Walk : EMovementState::Run);
}

void AVal_Character::_updateFootsteps(float DeltaTime)
{
    // crouched walking is completely silent
    if (!_charMovementComponent || bIsCrouched) return;

    float interval;
    switch (_movementState)
    {
        case EMovementState::Walk:  interval = walkStepInterval; break;
        case EMovementState::Run:   interval = runStepInterval;  break;
        default:
            _distanceSinceLastStep_ = 0.f;
            return;
    }

    const float stepDistance = _charMovementComponent->MaxWalkSpeed * interval;
    if (stepDistance <= 0.f) return;

    _distanceSinceLastStep_ += _charMovementComponent->Velocity.Size2D() * DeltaTime;
    if (_distanceSinceLastStep_ < stepDistance) return;

    _distanceSinceLastStep_ -= stepDistance;
    playMoveStateBasedAudioCue(
        ECharMovementSounds::Footstep,
        _isWalking ? 0.2f : 1.f,
        _isWalking ? 1.f : 0.8f
        );

    // if (_movementState == EMovementState::Run)
        // playMoveStateBasedAudioCue(ECharMovementSounds::Bass, .3f, 1.f);
}


AVal_PlayerController* AVal_Character::GetValPlayerController() const { return Cast<AVal_PlayerController>(GetController()); }
AVal_Character* AVal_Character::GetValCharacter() { return this; }
UVal_CharacterMovementComponent* AVal_Character::GetValMovementComponent() const { return Cast<UVal_CharacterMovementComponent>(GetCharacterMovement()); }
UVal_PlayerAnimInstance* AVal_Character::GetValAnimInstance() const { return Cast<UVal_PlayerAnimInstance>(characterMesh->GetAnimInstance()); }
UVal_PlayerInventory* AVal_Character::GetPlayerInventory() const { return _inventory; }

ACommonWeapon* AVal_Character::getEquippedWeapon() const
{
    return _inventory->getEquippedWeapon();
}

UVal_WeaponAnimConfig* AVal_Character::getCurrentAnimAsset() const
{
    ACommonWeapon* w = _inventory->getEquippedWeapon();
    return w ? w->getAnimAsset() : nullptr;
}

FOnWeaponChanged* AVal_Character::getOnWeaponChangedDelegate() 
{
    return &_onWeaponChangedDelegate_;
}

FOnWeaponStateChanged* AVal_Character::getOnWeaponStateChangedDelegate()
{
    return &_onWeaponStateChangedDelegate_;
}

FOnMovementStateChanged* AVal_Character::getOnMovementStateChangedDelegate()
{
    return &_onMovementStateChangedDelegate_;
}

FOnBulletFired* AVal_Character::getOnBulletFiredDelegate()
{
    return &_onBulletFiredDelegate_;
}

FRotator AVal_Character::getLastLookRotator() const
{
    return _lastLookRotation;
}
