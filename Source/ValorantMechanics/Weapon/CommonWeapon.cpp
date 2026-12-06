// Copyright 2025 swaroop. Personal Unreal Engine project inspired by VALORANT.


#include "CommonWeapon.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Camera/CameraComponent.h"
#include "Kismet/GameplayStatics.h"

#include "NiagaraFunctionLibrary.h"
#include "NiagaraComponent.h"
#include "Val_WeaponFireConfig.h"

#include "DrawDebugHelpers.h"
#include "Val_WeaponSFXConfig.h"
#include "AudioDevice.h"
#include "Sound/SoundWave.h"
#include "ValorantMechanics/Anim/Val_WeaponAnimInstace.h"

#include "ValorantMechanics/Player/Val_Character.h"
#include "ValorantMechanics/Player/PlayerComponents/Val_CharacterMovementComponent.h"
#include "ValorantMechanics/Core/Val_LocalPlayerSubsystem.h"
#include "ValorantMechanics/Core/Log.h"
#include "ValorantMechanics/Player/Controller/Val_PlayerController.h"
// #include "ValorantMechanics/Player/Controller/Val_PlayerController.h"


// Sets default values
ACommonWeapon::ACommonWeapon()
{
    PrimaryActorTick.bCanEverTick = false;

    weaponMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Weapon Mesh"));
    weaponMesh->CastShadow = false;
    weaponMesh->bCastDynamicShadow = false;
    weaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    weaponMesh->SetGenerateOverlapEvents(false);
    weaponMesh->SetSimulatePhysics(false);

    leftHandIK = CreateDefaultSubobject<USceneComponent>(TEXT("Left Hand IK Scene"));

    magazineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Magazine Mesh"));
    magazineMesh->CastShadow = false;
    magazineMesh->bCastDynamicShadow = false;
    magazineMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    magazineMesh->SetGenerateOverlapEvents(false);
    magazineMesh->SetSimulatePhysics(false);

    extraMagazineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Extra Magazine Mesh"));
    extraMagazineMesh->CastShadow = false;
    extraMagazineMesh->bCastDynamicShadow = false;
    extraMagazineMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    extraMagazineMesh->SetGenerateOverlapEvents(false);
    extraMagazineMesh->SetSimulatePhysics(false);

    scopeMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Scope Mesh"));
    scopeMesh->CastShadow = false;
    scopeMesh->bCastDynamicShadow = false;
    scopeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    scopeMesh->SetGenerateOverlapEvents(false);
    scopeMesh->SetSimulatePhysics(false);

    collisionBox = CreateDefaultSubobject<UBoxComponent>(TEXT("Collision Box"));
    collisionBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);


    _applyRenderOnTopParams_(true);

    this->_setupAttachments_();
}


#pragma region PUBLIC_GETTER_FUNCTIONS

USceneComponent* ACommonWeapon::getLeftHandIKComponent() const { return leftHandIK.Get(); }
UVal_WeaponFireConfig* ACommonWeapon::getWeaponFireConfig() const { return _weaponConfig.Get(); }
EWeaponType ACommonWeapon::getWeaponType() const { return _weaponType; }
EWeaponPickupType ACommonWeapon::getWeaponPickupType() const { return _weaponPickupType; }
UVal_WeaponAnimConfig* ACommonWeapon::getAnimAsset() const { return _animConfig; }

EFireMode ACommonWeapon::getWeaponFireMode() const
{
    return _weaponConfig ? _weaponConfig->fireMode : EFireMode::Manual;
}

float ACommonWeapon::getWeaponRunSpeed()
{
    // a weapon with no fire config (e.g. melee), or one whose runSpeed hasn't
    // been authored yet (still the 0.0f default), has no usable speed of its
    // own - fall back to the character's base movement speed rather than
    // freezing movement by writing a 0 into MaxWalkSpeed.
    if (_weaponConfig && _weaponConfig->runSpeed > 0.f) return _weaponConfig->runSpeed;
    const auto* movement = _ownerCharacter_ ? _ownerCharacter_->GetValMovementComponent() : nullptr;
    return movement ? movement->movementProperties.runSpeed : 0.f;
}

float ACommonWeapon::getWeaponWalkSpeed()
{
    if (_weaponConfig && _weaponConfig->runSpeed > 0.f) return _weaponConfig->runSpeed * .67f;
    const auto* movement = _ownerCharacter_ ? _ownerCharacter_->GetValMovementComponent() : nullptr;
    return movement ? movement->movementProperties.walkSpeed : 0.f;
}

USoundBase* ACommonWeapon::getRandomAttackSound() const
{
    if (!_sfxConfig || _sfxConfig->attack.Num() == 0) return nullptr;
    if (_sfxConfig->attack.Num() == 1) return _sfxConfig->attack[0].Get();
    return _sfxConfig->attack[FMath::RandRange(0, _sfxConfig->attack.Num() - 1)].Get();
}

#pragma endregion //PUBLIC_GETTER_FUNCTIONS


void ACommonWeapon::fireStart()
{
    LOGObjName(this, LogActor, Display, "weapon fire down");
    _isFireHeld = true;
    if (!_canFire() || _currMagAmmoCount_ == 0) return;

    switch (_weaponConfig->fireMode)
    {
    case EFireMode::Manual:
        _perGunShootBullet();
        break;
    case EFireMode::Semi_Automatic:
        // might need 
        _perGunShootBullet();
        break;
    case EFireMode::Automatic:
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleRefire_,
            this,
            &ACommonWeapon::_perGunShootBullet,
            _weaponConfig ? _weaponConfig->fireRate : 0.1f,
            true,
            0.f
        );
        break;
    }
}

void ACommonWeapon::fireEnd()
{
    LOGObjName(this, LogActor, Display, "weapon fire stop");
    _isFireHeld = false;

    float timeForNextShot = GetWorldTimerManager().GetTimerRemaining(_timerHandle_handleRefire_);
    GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);
    if (timeForNextShot > 0.f)
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleCooldownAfterFire_,
            FTimerDelegate(),
            timeForNextShot,
            false,
            timeForNextShot
        );

    _updateState(EWeaponState::Idle);
}


void ACommonWeapon::tryWeaponReload()
{
    // only reload if the mag is not already full, we have spare mags
    // and that we can actually reload
    if (!_weaponConfig ||
        _currMagCount_ == 0 ||
        _weaponState == EWeaponState::Equip_Default ||
        _weaponState == EWeaponState::Equip_Fast ||
        _weaponState == EWeaponState::Reloading ||
        _weaponState == EWeaponState::Blocked
    )
        return;


    _updateState(EWeaponState::Reloading);
    GetWorldTimerManager().SetTimer(
        _timerHandle_handleReload_,
        this,
        &ACommonWeapon::_onWeaponReloaded,
        _weaponConfig ? _weaponConfig->reloadTime : 1.f,
        false
    );
    LOGObjName(this, LogActor, Display, "reloading weapon; remaining mags: %d, current ammo: %d", _currMagCount_,
               _currMagAmmoCount_);
}

bool ACommonWeapon::tryWeaponPickUp(AVal_Character* ownerCharacter)
{
    /*
     * doing this on pickup method because once dropped, the material properties will create issues with rendering
     * we remove these values on drop
     */
    _applyRenderOnTopParams_(true);

    _ownerCharacter_ = ownerCharacter;
    SetOwner(_ownerCharacter_);

    _preloadAttackSounds_(true);
    return true;
}

bool ACommonWeapon::tryWeaponDrop()
{
    if (!canDrop()) return false;

    _applyRenderOnTopParams_(false);

    _ownerCharacter_ = nullptr;
    SetOwner(nullptr);
    return true;
}

// TODO implement
bool ACommonWeapon::trySwitchFireMode(EFireMode newMode)
{
    return false;
}

// assuming that the player can equip this weapon,
// we just proceed to equip this, because the player calls this function
void ACommonWeapon::weaponEquip(EEquipType type)
{
    PrimaryActorTick.bCanEverTick = true;
    SetActorHiddenInGame(false);

    _isEquipActive_ = true;
    _broadcastAssetChanged();

    // set correct equip state BEFORE starting the timer, and don't call
    // _onWeaponEquipped() immediately — let the timer do it.
    if (type == EEquipType::EquipFast)
    {
        _updateState(EWeaponState::Equip_Fast);
        // add timer for length Equip_Fast
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleEquip_,
            this,
            &ACommonWeapon::_onWeaponEquipped,
            _weaponConfig ? _weaponConfig->equipTimeFast : 0.1f,
            false
        );
    }
    else
    {
        _updateState(EWeaponState::Equip_Default);
        // add timer for length Equip_Default
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleEquip_,
            this,
            &ACommonWeapon::_onWeaponEquipped,
            _weaponConfig ? _weaponConfig->equipTimeDefault : 0.1f,
            false
        );
    }
}

void ACommonWeapon::weaponUnequip()
{
    PrimaryActorTick.bCanEverTick = false;
    SetActorHiddenInGame(true);
    _isFireHeld = false;
    _isEquipActive_ = false;

    GetWorldTimerManager().ClearTimer(_timerHandle_handleEquip_);
    GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);
    _updateState(EWeaponState::None);
}

// Called when the game starts or when spawned
void ACommonWeapon::BeginPlay()
{
    Super::BeginPlay();

    _weaponAnimInst = Cast<UVal_WeaponAnimInstace>(weaponMesh->GetAnimInstance());
    if (_weaponConfig)
    {
        _currMagAmmoCount_ = static_cast<uint8>(FMath::Clamp(_weaponConfig->magSize, 0, 255));
        _currMagCount_ = static_cast<uint8>(FMath::Clamp(_weaponConfig->magCount, 0, 255));
    }

    _preloadAttackSounds_(false);
}


// Called every frame
void ACommonWeapon::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (GEngine && _isEquipActive_)
    {
        GEngine->AddOnScreenDebugMessage(
            -1,
            0.f,
            FColor::White,
            FString::Printf(
                TEXT("current weapon: %s"),
                *StaticClass()->GetName()
            ));
        GEngine->AddOnScreenDebugMessage(
            -1,
            0.f,
            FColor::White,
            FString::Printf(
                TEXT("weapon state: %s"),
                *StaticEnum<EWeaponState>()->GetDisplayNameTextByValue(static_cast<int8>(_weaponState)).ToString()
            ));
        GEngine->AddOnScreenDebugMessage(
            -1,
            0.f,
            FColor::White,
            FString::Printf(
                TEXT("bullet count: %d"),
                _currMagAmmoCount_
            ));
    }
}


void ACommonWeapon::_onWeaponEquipped()
{
    _updateState(EWeaponState::Idle);
    if (_isFireHeld) fireStart();

    receiveOnWeaponEquipped();
    // whatever to do further    
}

void ACommonWeapon::_onWeaponReloaded()
{
    _updateState(EWeaponState::Idle);
    LOGObjName(this, LogActor, Display, "weapon reloaded");

    if (_currMagCount_ > 0)
        --_currMagCount_;

    _currMagAmmoCount_ = _weaponConfig->magSize;

    if (_isFireHeld)
    {
        fireStart();
        LOGObjName(this, LogActor, Display, "weapon reloaded and fire is held down");
    }
    receiveOnWeaponReloaded();
}

void ACommonWeapon::_onBulletShot(bool bHitSomething)
{
    if (auto* sound = getRandomAttackSound())
        UGameplayStatics::PlaySoundAtLocation(GetWorld(), sound, GetActorLocation());
    receiveOnBulletShot(bHitSomething, hit);
}


void ACommonWeapon::_updateState(EWeaponState newState)
{
    if (newState != EWeaponState::None && !_isEquipActive_) return;

    _weaponState = newState;
    if (_weaponAnimInst)
        _weaponAnimInst->updateWeaponStateChange(newState);

    // fire the character-level delegate (one-param consumed by AnimInstance)
    if (_ownerCharacter_)
    {
        _ownerCharacter_->getOnWeaponStateChangedDelegate()->Broadcast(newState);
        LOGObjName(this, LogActor, Display, "broadcasting state change to owner characters delegate: %d",
                   static_cast<uint8>(newState));
        LOGObjName(
            this,
            LogActor,
            Display,
            "broadcasting on character: %p, bound: %d",
            _ownerCharacter_.Get(),
            _ownerCharacter_->getOnWeaponStateChangedDelegate()->IsBound()
        );
    }
}


void ACommonWeapon::_broadcastAssetChanged()
{
    if (!_ownerCharacter_) return;
    _ownerCharacter_->getOnWeaponChangedDelegate()->Broadcast(_animConfig);
}

void ACommonWeapon::_reduceMagAmmoCount(uint8 count)
{
    if (_currMagAmmoCount_ > 0)
        _currMagAmmoCount_ -= count;
}

void ACommonWeapon::_reduceMagCount(uint8 count)
{
    if (_currMagCount_ > 0)
        _currMagCount_ -= count;
}

FVector ACommonWeapon::_viewModelWPO(const FVector worldPos, const FVector offset) const
{
    FMinimalViewInfo view;
    AVal_PlayerController* pc;

    if (_ownerCharacter_ && _ownerCharacter_->IsLocallyControlled())
    {
        pc = Cast<AVal_PlayerController>(_ownerCharacter_->GetController());
        view = pc->PlayerCameraManager->GetCameraCacheView();
    }
    else
        return FVector::ZeroVector;

    /**
     * following calculations are derived from the FOV/CLIP fix material function at:
     * /Game/Content/Common/MF_FOV_and_clip_fix
     *
     * credits to Jack French for the code
     * [https://www.youtube.com/watch?v=zqfzvHCcvZs]
     */
    const FRotationMatrix R(view.Rotation);
    const FVector fwd = R.GetScaledAxis(EAxis::X);
    const FVector right = R.GetScaledAxis(EAxis::Y);
    const FVector up = R.GetScaledAxis(EAxis::Z);

    const FVector p = (worldPos - view.Location) + right * offset.X + up * offset.Y + fwd * offset.Z;

    // fov correction
    const float TanCur = FMath::Tan(FMath::DegreesToRadians(view.FOV * 0.5f));
    const float TanTarget = FMath::Tan(FMath::DegreesToRadians(targetFOV * 0.5f));
    const float Ratio = TanCur / TanTarget;
    const FVector Axial = fwd * FVector::DotProduct(p, fwd);
    const FVector Q = Axial + (p - Axial) * Ratio;

    // depth calc
    const float Near = GNearClippingPlane;
    const FVector Dir = Q.GetSafeNormal();
    const float CosT = FVector::DotProduct(Dir, fwd);
    const FVector NearPt = (Dir / CosT) * Near;
    const FVector D = Q - NearPt;
    const float Step = (FVector::DotProduct(D, fwd) <= 0.f) ? 1.f : 0.f;
    const float S = FMath::Max(Step, targetRenderScaleInDepth);

    return view.Location + NearPt + D * S;
}


/*
 * resolves the trace and spawns its vfx. sfx - and anything else some weapon
 * wants to do differently on a shot - goes through the overridable
 * _onBulletShot(), not in here.
 */
void ACommonWeapon::_shootBullet(
    /*
     * TODO parameters for adjusting the error in fire, in degrees
     */
)
{
    if (!_ownerCharacter_ || !_weaponConfig || _currMagAmmoCount_ <= 0) return;

    FCollisionQueryParams queryParams = FCollisionQueryParams(SCENE_QUERY_STAT(WeaponTrace), false, _ownerCharacter_);

    // TODO: update to gameplay camera once implemented
    const auto& e = _ownerCharacter_->characterMeshCamera;
    if (!e) return; // guard against null camera

    const FVector startPoint = e->GetComponentLocation();
    const FVector endPoint = e->GetForwardVector() * _weaponConfig->maxRange + startPoint;

    const bool bHitSomething = GetWorld()->LineTraceSingleByChannel(hit, startPoint, endPoint, ECC_Visibility,
                                                                    queryParams);

    if (bHitSomething && impactParticle)
    {
        UNiagaraFunctionLibrary::SpawnSystemAtLocation(
            GetWorld(),
            impactParticle,
            hit.ImpactPoint,
            hit.ImpactNormal.Rotation(),
            FVector(1, 1, 1),
            true,
            true,
            ENCPoolMethod::AutoRelease,
            true);
    }

    /*
    #if WITH_EDITOR
        // draw debug line from the gun to the hit point - green if hit, red if no hit
        DrawDebugLine(
            GetWorld(),
            startPoint,
            bHitSomething ? hit.ImpactPoint : endPoint,
            bHitSomething ? FColor::Emerald : FColor::Orange,
            false,
            5.0f,
            0,
            1.0f
        );
        // hit point circle
        if (bHitSomething)
            DrawDebugSphere(
                GetWorld(),
                hit.ImpactPoint,
                48.f,
                16.f,
                bHitSomething ? FColor::Emerald : FColor::Orange,
                false,
                5.f,
                0,
                1.0f
            );
    #endif
    */

    if (muzzleParticle)
    {
        UNiagaraComponent* spawnedSystem = UNiagaraFunctionLibrary::SpawnSystemAttached(
            muzzleParticle,
            weaponMesh,
            _socketData.muzzleSocket,
            FVector::ZeroVector,
            FRotator::ZeroRotator,
            FVector(100.0f, 100.0f, 100.0f),
            EAttachLocation::SnapToTarget,
            true,
            ENCPoolMethod::AutoRelease,
            true,
            true
        );
        // SpawnSystemAttached can return null if the pool is exhausted
        if (spawnedSystem) spawnedSystem->Activate();
    }

    _onBulletShot(bHitSomething);

    _reduceMagAmmoCount(1);

    LOGObjName(this, LogActor, Display, "bullet shot; current ammo: %d", _currMagAmmoCount_);
    LOGObjName(this, LogTemp, Warning, "weapon trace start: %s", *startPoint.ToString());
    LOGObjName(this, LogTemp, Warning, "weapon trace end:   %s", *endPoint.ToString());
}

void ACommonWeapon::_perGunShootBullet()
{
    const EFireMode e = getWeaponFireMode();
    const bool cooldown = _isWeaponOnCooldown();
    if (cooldown && e == EFireMode::Automatic)
    {
        GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);
        
        float const remaining = GetWorldTimerManager().GetTimerRemaining(_timerHandle_handleCooldownAfterFire_);
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleRefire_,
            this,
            &ACommonWeapon::_perGunShootBullet,
            _weaponConfig ? _weaponConfig->fireRate : 0.1f,
            true,
            remaining + 0.01f
        );
        return;
    }
    if (cooldown) return;
    
    
    if (_currMagAmmoCount_ > 0 && _isFireHeld)
    {
        _updateState(EWeaponState::Firing);
        LOGObjName(this, LogActor, Display, "_perGunShootBullet with ammo count: %d", _currMagAmmoCount_);
    }
    _shootBullet();
}


bool ACommonWeapon::_canFire() const
{
    if (!_weaponConfig ||
        _weaponState == EWeaponState::Equip_Default ||
        _weaponState == EWeaponState::Equip_Fast ||
        _weaponState == EWeaponState::Reloading ||
        _weaponState == EWeaponState::Blocked)
        return false;

    // check current mag ammo instead of total ammo available
    // since total ammo can be non-zero but currently available is still zero
    if (_currMagAmmoCount_ <= 0)
    {
        LOGObjName(this, LogTemp, Display, "cannot fire: no ammo");
        return false;
    }

    return !_isWeaponOnCooldown() && _isFireHeld;
}

bool ACommonWeapon::_isWeaponOnCooldown() const
{
    return GetWorldTimerManager().IsTimerActive(_timerHandle_handleCooldownAfterFire_);
}


void ACommonWeapon::_setupAttachments_() const
{
    magazineMesh->SetupAttachment(weaponMesh, _socketData.magazineMainSocket);
    extraMagazineMesh->SetupAttachment(weaponMesh, _socketData.magazineExtraSocket);
    scopeMesh->SetupAttachment(weaponMesh, _socketData.reflexSocket);
    collisionBox->SetupAttachment(weaponMesh);
    leftHandIK->SetupAttachment(weaponMesh, _socketData.leftHandTargetSocket);
}

void ACommonWeapon::_preloadAttackSounds_(bool bSynchronous) const
{
    // if (!_sfxConfig) return;
    //
    // const UWorld* world = GetWorld();
    // FAudioDeviceHandle audioDevice = world ? world->GetAudioDevice() : FAudioDeviceHandle();
    // if (!audioDevice) return;
    //
    // for (const auto& sound : _sfxConfig->attack)
    // {
    //     USoundWave* wave = Cast<USoundWave>(sound.Get());
    //     if (!wave) continue;
    //
    //     if (wave->IsStreaming())
    //     {
    //         LOGObjName(this, LogTemp, Warning,
    //             "attack sfx %s is set to stream - Precache can't preload it, turn streaming off or set Loading Behavior to Retain on Load",
    //             *wave->GetName());
    //         continue;
    //     }
    //
    //     audioDevice->Precache(wave, bSynchronous, /* bTrackFirstRequest */ true, /* bForceFullDecompression */ true);
    // }
}

void ACommonWeapon::_applyRenderOnTopParams_(bool isPickup)
{
    auto createAndApply = [&, isPickup](UMeshComponent* mesh, UMaterialInstanceDynamic*& mid)
    {
        if (!mesh) return;

        if (!mid)
        {
            UMaterialInterface* base_mat = mesh->GetMaterial(0);
            if (!base_mat) return;
            mid = UMaterialInstanceDynamic::Create(base_mat, this);
            mesh->SetMaterial(0, mid);
        }

        mid->SetScalarParameterValue(TEXT("Target FOV"), isPickup ? targetFOV : 90.f);
        mid->SetScalarParameterValue(TEXT("Scale in Depth"), isPickup ? targetRenderScaleInDepth : 1.f);
    };

    createAndApply(weaponMesh, _midBody_);
    createAndApply(magazineMesh, _midMag_);
    createAndApply(extraMagazineMesh, _exMidMag_);
    createAndApply(scopeMesh, _midScope_);
}


#pragma region derived weapons
APrimaryWeapon::APrimaryWeapon()
{
    PrimaryActorTick.bCanEverTick = true;

    _weaponType = EWeaponType::Primary;
    _weaponPickupType = EWeaponPickupType::Pickupable;
}

ASecondaryWeapon::ASecondaryWeapon()
{
    PrimaryActorTick.bCanEverTick = true;

    _weaponType = EWeaponType::Secondary;
    _weaponPickupType = EWeaponPickupType::Pickupable;
}

ATacticalKnife::ATacticalKnife()
{
    PrimaryActorTick.bCanEverTick = true;

    _weaponType = EWeaponType::Melee;
    _weaponPickupType = EWeaponPickupType::NonPickupable;
}

#pragma endregion
